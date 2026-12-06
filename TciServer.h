/*
 * TciServer - remote control of MicronSDR (Micron-TRX) by TCI, the Transceiver Control Interface
 * of ExpertSDR3 (github.com/ExpertSDR3/TCI), as Thetis does it (TCIServer.cs, MW0LGE):
 *   a WebSocket server; text frames carry the commands "name:arg,arg,...;" both ways,
 *   binary frames the audio / IQ streams (a 64 byte header + the samples).
 *
 * Model given to the clients: trx_count 1 (the transmitter and RX1), channels_count 2:
 *   channel 0 = VFO A (RX1), channel 1 = VFO B (RX2 / the Split TX frequency).
 * Commands: vfo, dds, if, modulation, rx_filter_band, trx (also ",tci": the TX audio from the
 *   client), tune, drive, tune_drive, split_enable, rit_enable / rit_offset, xit (none: false / 0),
 *   rx_enable, rx_channel_enable (RX2), volume, mute, rx_mute, mon_enable, mon_volume, sql_enable,
 *   sql_level, rx_nb / nr / anf / bin_enable, lock, start / stop, rx_smeter, rx_sensors_enable,
 *   tx_sensors_enable, cw_keyer_speed / cw_macros_speed, digl_offset / digu_offset,
 *   iq_samplerate, iq_start / iq_stop, audio_samplerate, audio_start / audio_stop,
 *   audio_stream_sample_type / channels / samples, tx_stream_audio_buffering,
 *   spot / spot_delete / spot_clear (accepted, not shown). The changes made on the program go to
 *   the clients (the state is compared every "Updates every" ms).
 * Streams: the receiver audio (RX1 + RX2 as heard, before the volume) at 48 / 24 / 16 / 12 / 8 kHz,
 *   int16 / int24 / int32 / float32, mono / stereo; the receiver IQ (48 kHz, float32); the TX audio
 *   of the client: TX_CHRONO requests, TX_AUDIO_STREAM answers, into the transmitter instead of
 *   the microphone.
 *
 * Threads: everything in the GUI thread, except rxAudio() / iq() / txAudio(): the audio thread,
 * through lock-free rings.
 * Settings: Options -> Remote -> TCI (the widgets are made by Options), saved in Options.ini
 * (group TCI) by this class.
 */
#ifndef TCISERVER_H
#define TCISERVER_H

#include <QObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QElapsedTimer>
#include <QList>
#include <QString>
#include <QStringList>
#include <atomic>
#include <vector>

class MicronSDR;
class Options;

// single producer / single consumer float ring (the audio thread <-> the GUI thread)
class TciRing
{
public:
    explicit TciRing(int log2size);
    int  write(const float *d, int n);      // what does not fit is dropped
    int  read(float *d, int n);
    int  avail() const;
    void reset();                           // only while the other side does not use it
private:
    std::vector<float> buf;
    size_t mask;
    std::atomic<size_t> wr, rd;
};

// integer rate change by f (48 kHz <-> 48 / f kHz): windowed-sinc FIR
class TciRate
{
public:
    TciRate() : f(1), pos(0), phase(0) {}
    void setFactor(int factor);
    int  factor() const { return f; }
    void reset();
    int  decimate(const float *in, int n, float *out);      // n in, about n / f out
    int  interpolate(const float *in, int n, float *out);   // n in, n * f out
private:
    int f;
    std::vector<float> h;           // the filter (gain 1)
    std::vector<float> hist;        // the input history, twice (no wrap in the sums)
    int pos, phase;
};

struct TciClient;

class TciServer : public QObject
{
    Q_OBJECT
public:
    TciServer(MicronSDR *sdr, Options *opt, QObject *parent = 0);
    ~TciServer();

    void loadSettings();            // and the server on / off as saved
    void saveSettings();

    // audio thread
    void rxAudio(const float *l, const float *r, unsigned long n);  // the receiver audio
    void iq(const float *l, const float *r, unsigned long n);       // the receiver IQ (right = I)
    void txAudio(float *l, float *r, unsigned long n);              // the TX audio of the client
    bool txAudioOn() const { return txActive.load(std::memory_order_acquire); }

    void setRxDbm(float dbm) { rxDbm = dbm; }   // the S-meter (meter timer)

private slots:
    void onEnable(bool on);
    void onNewConnection();
    void onReadyRead();
    void onDisconnected();
    void onStateTimer();
    void onStreamTimer();

private:
    MicronSDR *sdr;
    Options *opt;
    QTcpServer *server;
    QList<TciClient *> clients;
    QTimer *stateTimer, *streamTimer;
    QElapsedTimer clock;
    bool loading;

    // streams
    std::atomic<bool> wantAudio, wantIq, txActive, swapIq;
    TciRing rxRing, iqRing, txRing;
    TciClient *txOwner;             // the client whose TX audio is transmitted
    TciRate txUp;
    TciRate iqUpI, iqUpQ;           // IQ stream at 96 kHz
    qint64  lastMsgMs;              // the last message of a client (the TX watchdog)
    int     txUpRate;
    int     chronoOut;              // TX_CHRONO sent, not answered yet
    qint64  chronoLastMs;
    bool    txByTci;                // our MOX (trx:..,true)
    float   rxDbm;

    // the state last sent
    struct State
    {
        bool valid;
        qint64 dds, vfoA, vfoB;
        QString mode;
        int flo, fhi;
        bool trx, tune, split, ritOn, mute, rx2, sqlOn, nb, nr, anf, bin, lock, start, mon;
        int drive, tuneDrive, rit, volDb, sql, monDb, cwSpeed, digl, digu;
    };
    State last;
    State readState();
    QStringList stateCommands(const State &s, const State *prev);

    void startServer();
    void stopServer();
    void updateStatus(const QString &err = QString());
    void updateWants();
    void log(bool in, const QString &s);

    // WebSocket
    void handshake(TciClient *c);
    void parseFrames(TciClient *c);
    void sendFrame(TciClient *c, int opcode, const QByteArray &data);
    void sendText(TciClient *c, const QString &s);
    void sendAll(const QString &s);
    void sendBinary(TciClient *c, const QByteArray &d);
    void closeClient(TciClient *c);

    // commands
    void command(TciClient *c, const QString &cmd);
    void sendInit(TciClient *c);
    void binaryFrame(TciClient *c, const QByteArray &d);
    void setTrx(TciClient *c, bool on, bool tciAudio);
    void txStop();

    // helpers on the main window
    int     modeOf0();
    QString modeName(int m);
    int     modeFromName(const QString &n, qint64 freq);
    void    focusRx1();
    qint64  vfoA();
    qint64  vfoB();
    qint64  dds();
    void    setVfoA(qint64 f);
    void    setVfoB(qint64 f);
    int     sampleRate();
    int     iqRate();
    void    txRelease();            // our transmission off (the TX watchdog, the client gone)

    QByteArray streamHeader(int rx, int rate, int type, int length, int stream, int channels);
    void   sendRxAudio(TciClient *c, const float *st, int n);
};

#endif // TCISERVER_H
