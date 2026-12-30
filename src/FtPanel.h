/*
 * FtPanel - the window "MicronSDR FTX Decoder": the FT8 / FT4 / WSPR receiver (decoding only),
 * a window of its own while the FTX mode is on (button FTX of the bottom bar; closing the
 * window ends FTX); its place and size are kept:
 *   - the mode (FT8 / FT4 / WSPR), the band and the dial frequency (the standard frequencies,
 *     editable; WSPR: the WSPR dial frequencies, the signals at 1400 .. 1600 Hz);
 *   - UTC, the T/R period, DT of the stations heard, the input level;
 *   - Band activity: all the decodes (UTC, dB, DT, Hz, message, country, km, azimuth);
 *   - Stations: everybody heard (callsign, locator, country, distance, best / last SNR, ...);
 *   - the settings of the mode (callsign, locator, depth, AP, range, time correction, PSK
 *     Reporter with the antenna, FT8: the early decode at 11.8 s, the distances in km or
 *     miles); all saved in Options.ini (group FT).
 *   WSPR: 2 min periods (even minutes), the messages "CALL GRID dBm"; the column AP shows the
 *   drift (Hz); AP and the search range are not used; no PSK Reporter spots (WSPR spots
 *   belong to wsprnet.org).
 * Country, continent, zones: cty.dat (AD1C, next to the program).
 */
#ifndef FTPANEL_H
#define FTPANEL_H

#include <QWidget>
#include <QHash>
#include <QSet>
#include <QDateTime>
#include <QPointer>
#include "FtUnit.h"
#include "FtTx.h"
#include "FtNet.h"
#include "FtUdp.h"
#include "FtxMapStation.h"

class QTableWidget;
class QTableWidgetItem;
class QSplitter;
class QComboBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QLineEdit;
class QSpinBox;
class QCheckBox;
class QGroupBox;
class QTimer;
class QButtonGroup;
class QGridLayout;
class QVBoxLayout;
class QSettings;
class PskReporter;
#include "FtWaterfall.h"

class FtPanel : public QWidget
{
    Q_OBJECT
public:
    FtPanel(FtUnit *unit, QWidget *parent = 0);
    ~FtPanel();

    void loadSettings();
    void saveSettings();
    int  mode() const { return curMode; }
    void setMode(int mode);             // FtUnit::FT8 / FT4 / WSPR
    qint64 dialHz() const { return dial; }
    void setDialShown(qint64 hz);       // the dial frequency the receiver is on
    void start();                       // the FT mode on: tune, decode
    void stop();
    void showWindow(const QRect &mainGeom);     // shown (its place kept; the first time: next to the main window)
    void hideWindow();
    FtWaterfall *waterfall() const { return wf; }  // the main window puts it under its panorama
    // the transmitter: the main window plays its audio (audio thread) and keys MOX on pttRequest
    FtTx *txUnit() { return &ftx; }
    bool transmitting() const { return txOn; }
    int  txFreqHz() const { return txFreq; }
    int  rxFreqHz() const { return rxFreq; }
    // the transmission on: its period (UTC ms / the period) and its message (the remote mode: the
    // server makes the waveform and keys its transmitter at the time, micron-server "FTX transmit")
    qint64  txPeriodIdx() const { return txIdx; }
    QString txMessageNow() const { return txMsgNow; }
    void txAborted();                           // MOX released by hand (or refused): TX off, Enable TX off
    void setTxAllowed(bool on);                 // SDR-Micron (a receiver): Enable TX off and disabled
    void txNote(const QString &text);           // a word of the main window on the TX (shown)
    void notePower(double watts);               // the power meter while FTX transmits (the log)
    int waterfallHeight() const { return wfHeight; }
    // v416 (AetherSDR 1131): the map under the waterfall (FtxMapView) -- the stations heard on
    // this band for the last maxAgeSec seconds, my place, a station called from the map
    QVector<FtxMapStation> mapStations(int maxAgeSec) const;
    bool mapHome(double &lat, double &lon, QString &label) const;
    void callStationByCall(const QString &call);
    bool milesShown() const;
    // v416: the waterfall's height for 4 periods of the mode (its lines: FtUnit, 0.34 s)
    int waterfallPeriodsHeight() const;
    static const int PANEL_WIDTH = 600;         // (not used: both decoder windows are windows of their own)

signals:
    void tuneRequest(qint64 dialHz);    // the receiver to this dial frequency (USB)
    void modeChanged(int mode);
    void closed();                      // the window closed by the user: FTX off
    void pttRequest(bool on);           // the transmitter: MOX on / off
    void txRearmed();                   // the message changed just after the start (the same period)
    void txHalted();                    // Halt TX (the remote server: its transmission off now)
    void stationsChanged();             // v416: the map to be drawn again

protected:
    void closeEvent(QCloseEvent *e) override;
    bool eventFilter(QObject *o, QEvent *e) override;

private slots:
    // v406: partial - one decode as soon as it is found (FtUnit::decodeFound): shown; the counts,
    // the status line and the auto sequence at the end of the call
    void onDecoded(qint64 periodStartMs, int mode, QVector<FtUnit::Decode> list, int decodeMs, bool early = false,
                   bool partial = false);
    void onTick();
    void onBand(int index);
    void onFreqEdited();
    void applySettings();

private:
    struct Entity { QString name, cont; int cq, itu; double lat, lon; };
    struct Station
    {
        QString call, grid, country, cont;
        int bestSnr, lastSnr, count;
        double km, az;
        QDateTime last;
        bool cq;
        // v416 (AetherSDR 1131): for the map -- the band, the last message and its kind
        QString band, msg;
        QDateTime heardAt;             // when it was decoded (the clock: Clear)
        int freq = 0;
        bool toMe = false, fin = false;
    };
    QDateTime mapClearedAt;            // v416: Clear empties the map too
    FtUnit *unit;
    PskReporter *psk;
    int curMode;
    qint64 dial;
    bool running;
    int rxFreq, txFreq;
    void offsetUi();                   // v408: auto on - the field disabled, the correction in use shown
    // v410: the time correction is the unit's (FtUnit::setTimeCorr), one for all the modes and
    // windows; syncTimeUi() when it changes (here or in the JS8 window)
    void syncTimeUi();
    // v410: the decoder input of every period into WAV files (off at every start), and WAV
    // files decoded as periods of the receiver (a reference to compare with)
    QCheckBox *chbSaveWav = nullptr;
    QPushButton *pbDecWav = nullptr;
    QString wavDir;
    void decodeWavFiles();
    int autoSaved;                     // the automatic time correction saved (ms)

    QButtonGroup *bgMode;
    QComboBox *cbBand, *cbFreq;
    QLabel *lbUtc, *lbDt, *lbLevel, *lbStat, *lbRx, *lbPsk;
    QProgressBar *pbPeriod;
    QTableWidget *twAct;
    // v415 (AetherSDR 1175, 1176): the Rx frequency window, as WSJT-X -- a table above Band
    // activity (the border between the two dragged by hand, kept), shown by a check box of
    // Settings: the decodes at the RX frequency (+-kRxWinHz), the messages to my call and my
    // transmissions; a double click calls as in Band activity. Not in WSPR.
    static const int kRxWinHz = 10;
    QTableWidget *twRx = nullptr;
    QSplitter *spAct = nullptr;
    QCheckBox *chbRxWin = nullptr;
    qint64 lastPeriodRx = 0;
    void rxWinUi();
    void addRxRow(int actRow, qint64 periodStartMs);
    void addPeriodLine(QTableWidget *t);
    void syncRxColumns();
    // v415 (AetherSDR 1191): filters of Band activity above it -- rows hidden, not removed. The
    // row's kind (kActFlags: callable CQ/73, to me, worked on this band) and its continent
    // (kActCont) are kept on its message cell.
    static const int kActFlags = Qt::UserRole + 10;
    static const int kActCont = Qt::UserRole + 11;
    enum { ActCallable = 1, ActToMe = 2, ActWorked = 4 };
    QComboBox *cbActShow = nullptr, *cbActCont = nullptr;
    QCheckBox *chbActHideWorked = nullptr, *chbActDx = nullptr;
    QLineEdit *leActFind = nullptr;
    QWidget *actFilterBar = nullptr;
    bool actRowShown(int row, const QString &myCont) const;
    void applyActFilter();
    bool colFitting = false;                   // the columns set by the program (not by hand)
    void fitColumns();
    void onColumnResized(int col, int oldSize, int newSize);
    QPushButton *pbSettings, *pbClear;
    QCheckBox *pbWf;                           // the waterfall shown (settings)
    QLabel *lbTx;
    QPointer<FtWaterfall> wf;
    int wfHeight = 170;
    QSpinBox *sbWf0, *sbWf1;
    void showWaterfall();
    void wfSettings();                         // the range, the search range, RX / TX, the mode
    QGroupBox *gbSet;
    QLineEdit *leCall, *leGrid, *leAnt, *leRig;
    QComboBox *cbDepth;
    QCheckBox *chbAp, *chbPsk, *chbAutoT, *chbEarly, *chbMiles;
    // v410: the MTD check box and its threads (v405) are gone
    QSet<QString> shownMsgs;           // the messages of the period shown (early + full: once)
    QSet<QString> streamedKeys;        // v406: ... shown during the decoder call now
    int earlyCount = 0;                // the early decodes of msgsPeriod
    qint64 msgsPeriod = 0;             // the period of shownMsgs
    QString dist(double km) const;     // km or miles (the setting), "" for none
    void distUnitsUi();
    QSpinBox *sbFa, *sbFb, *sbOffset;
    QTimer *tick;

    // cty.dat
    QVector<Entity> ents;
    QHash<QString, int> pfx;           // prefix -> entity
    QHash<QString, int> exact;         // =CALL -> entity
    bool ctyLoaded;
    // v415 (for Hide worked, AetherSDR 1191): the calls of the log by band ("CALL|20m")
    QSet<QString> wkCallBand;
    QSet<QString> wkCall, wkEntBand;   // v416 (the map's colours, AetherSDR 389): the calls, "entity|band"
    QSet<int> wkEnt;                   //   and the entities of the log
    bool wkLoaded = false;
    void loadWorked();
    void addWorked(const QString &call, const QString &band);
    void loadCty();
    int  entityOf(const QString &call) const;

    // everybody heard (not shown): the locators of the stations for the PSK Reporter spots of the
    // messages without one
    QHash<QString, Station> stations;
    QList<double> dtHist;              // DT of the last decodes (average)
    qint64 lastPeriodShown;

    static const int BANDS = 11;
    static const char *bandName[BANDS];
    static const qint64 defFreq[3][BANDS];     // FT8, FT4, WSPR (0 = none)
    qint64 freqs[3][BANDS];                    // the frequencies in use (edited ones saved)
    int    bandOf[3];                          // the band of each mode
    static int modeIndex(int mode) { return mode == FtUnit::FT8 ? 0 : mode == FtUnit::FT4 ? 1 : 2; }
    static QString modeKey(int mi) { return mi == 2 ? QString("W") : QString::number(mi); }   // Options.ini (2 was FT2)
    void modeUi();                             // WSPR: the controls it does not use off
    QByteArray winGeom;                        // the place of the window (Options.ini FT/WindowGeometry)
    void fillBands();
    void tuneBand();
    void addStation(const QString &call, const QString &grid, int snr, bool cq, const QDateTime &t,
                    const QString &band = QString(), const QString &msg = QString(), int freq = 0,
                    bool toMe = false, bool fin = false);   // v416: band .. fin for the map
    // ---- the transmitter (FtPanelTx.cpp) ----
    FtTx ftx;
    QWidget *wTx;
    QLineEdit *leDx, *leDxGrid;
    QSpinBox *sbRpt;
    QPushButton *pbEnable, *pbHalt, *pbGen;
    QCheckBox *chbTx1st, *chbAutoSeq;
    // v415 (AetherSDR 1198): "RX=TX" after Auto seq -- the receive and the transmit audio
    // frequency kept equal: whichever is moved, the other follows (syncRxTx, from wfSettings,
    // which every change of either goes through). Not in WSPR.
    QCheckBox *chbRxTx = nullptr;
    int lastSyncRx = -1, lastSyncTx = -1;
    void syncRxTx();
    QLabel *lbTxState, *lbDxLbl, *lbGridLbl, *lbRptLbl;
    QLineEdit *leTx[6];
    QPushButton *rbTx[6];
    QButtonGroup *bgTx;
    QCheckBox *chbHoldTx, *chbOff73;
    QSpinBox *sbWatchdog, *sbWsprPwr, *sbWsprPct;
    QTimer *txTick;
    bool txOn = false;
    qint64 txIdx = -1, lastTxIdx = -1;          // the period of the TX now / the last one (index)
    int txSent = -1;                            // the Tx message (0..5) sent last
    QString txMsgNow;                           // the text of the message on the air
    qint64 lastAction = 0;                      // the watchdog: the last action of the user (ms)
    QSet<qint64> txPeriodsMs;                   // the periods of my transmissions: not decoded
    struct Enc { QVector<int> tones; QString sent; };
    QHash<QString, Enc> encCache;
    QSet<QString> encPending;
    qint64 wsprDecidedIdx = -1;
    bool wsprTxThis = false;
    bool rr73Sent = false;                      // RR73 sent: the answer of the DX waited for
    // wsprnet.org, the log of the QSOs, QRZ.com (FtNet.h)
    WsprNet *wnet;
    QrzLog *qrz;
    QCheckBox *chbWsprNet;
    QLineEdit *leQrzKey;
    QPushButton *pbQrz;
    FtLog::Qso qso;                             // the QSO now (its call empty: none)
    bool qsoLogged = false;
    double qsoPowerW = 0;
    void startQso(const QString &call, const QString &grid);
    void logQso();
    void qrzUi();
    void wsprSpots(qint64 periodStartMs, const QVector<FtUnit::Decode> &list);
    void buildTxUi(QVBoxLayout *v);
    void addTxSettings(QGridLayout *g, int row);
    void loadTxSettings(QSettings &st);
    void saveTxSettings(QSettings &st);
    void genMessages();
    void selectTx(int i);
    void onTxTick();
    void startTx(qint64 idx);
    void finishTx();
    void haltTx();
    void userAction();
    void onEncoded(int mode, QString msg, QVector<int> tones, QString sent);
    void autoSeq(qint64 periodStartMs, const QVector<FtUnit::Decode> &list, bool early);
    int  replyFor(const QStringList &w, bool &done) const;
    void callStation(int row, QTableWidget *t = nullptr);   // v415: t (null: Band activity)
    void addTxRow(const QString &msg, qint64 periodStartMs);
    QString encKey(int mode, const QString &m) const { return QString::number(mode) + "|" + m; }
    QString currentTxMsg() const;
    bool encodedNow(const QString &msg, Enc &e);    // cached, else asked for (false)
    void txUi();
    std::vector<float> waveOf(const Enc &e) const;
    int  txStartOffMs() const { return curMode == FtUnit::WSPR ? 1000 : 500; }
    int  txLateMs() const { return curMode == FtUnit::WSPR ? 2000 : curMode == FtUnit::FT4 ? 1000 : 2000; }
    static QString rpt(int db);
    static QString strip(const QString &call) { QString c = call; return c.remove('<').remove('>'); }

    // ---- v407, as AetherSDR build 1135: the UDP protocol of WSJT-X (FtUdp.h, FtPanelUdp.cpp) ----
    FtUdp *udp = nullptr;
    QCheckBox *chbUdp = nullptr, *chbUdpAccept = nullptr;
    QLineEdit *leUdpHost = nullptr;
    QSpinBox *sbUdpPort = nullptr;
    bool udpDecoding = false;           // Status "Decoding": from the end of a period to its decodes
    QString udpGridSaved;               // my locator of the settings while a Location of the server is used
    struct UdpDec
    {
        bool wspr = false;
        QTime time;
        int snr = 0;
        double dt = 0;
        quint32 df = 0;
        QString mode, msg;
        bool low = false;
        quint64 freqHz = 0;
        int drift = 0, dbm = 0;
        QString call, grid;
    };
    QList<UdpDec> udpDecs;              // the band activity as sent (Replay)
    struct UdpHl { QColor bg, fg; };
    QHash<QString, UdpHl> udpHl;        // Highlight Callsign of all the periods (not "last only")
    void buildUdpUi(QGridLayout *g, int row);
    void loadUdpSettings(QSettings &st);
    void saveUdpSettings(QSettings &st);
    void udpApply();                    // the settings -> FtUdp (and the status)
    void udpStatus(bool force = false);
    void udpDecoded(qint64 periodStartMs, int mode, const FtUnit::Decode &d, int row);
    void udpCleared();                  // Clear by hand: the server told
    void udpQsoLogged();
    void udpReply(QTime time, int snr, double dt, quint32 df, QString mode, QString message, bool low, quint8 mods);
    void udpHighlight(const QString &call, const QColor &bg, const QColor &fg, bool lastOnly);
    void udpHighlightCell(QTableWidgetItem *it, const QColor &bg, const QColor &fg);
    void udpHighlightRow(int row);      // the highlights kept, on a new row
    void udpLocation(const QString &loc);
    void udpFreeText(const QString &text, bool send);
    void udpConfigure(const QString &mode, quint32 rxDf, const QString &dxCall, const QString &dxGrid, bool generate);
    static QString udpModeName(int mode);   // "FT8", "FT4", "WSPR"
    static QString udpModeChar(int mode);   // the mode of a Decode: "~" FT8, "+" FT4 (as WSJT-X)

    static bool isCall(const QString &w);
    static bool isGrid4(const QString &w);
    static bool isGrid6(const QString &w);
    static bool gridToLatLon(const QString &g, double &lat, double &lon);
    static void distAz(double lat1, double lon1, double lat2, double lon2, double &km, double &az);
};

#endif // FTPANEL_H
