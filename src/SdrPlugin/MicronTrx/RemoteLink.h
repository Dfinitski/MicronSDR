/*
 * RemoteLink - the connection to micron-server (the remote mode, see micron-server PROTOCOL.md):
 * a WebSocket client in its own thread (QTcpSocket in the blocking mode, no event loop):
 *   - the text commands "name:args;" both ways (the server's to the callback);
 *   - the binary frames of protocol 2.0 (small headers):
 *     RX_AUDIO / TX_AUDIO: type, codec, frame number u16 + Opus 16 kHz mono 20 ms; RX: decoded
 *     (libopus.dll, loaded at run time) -> 16 -> 48 kHz (polyphase FIR) -> the audio callback
 *     (960 samples per frame); TX: 16 kbit/s;
 *     BAND_SCOPE: 20-byte header + 8-bit levels (base + 12 * byte, 1/24 dB) or, full (no
 *     micron_compress), the packed 12-bit frame of the device -> the scope callback;
 *     WB (v398): the WB window's result, worked out by the server (micron_wb) -> the WB callback;
 *   - ping / pong, the byte counters (the data rates in the window title), the round trip time.
 * The callbacks run in the link thread.
 */
#ifndef REMOTELINK_H
#define REMOTELINK_H

#include <QThread>
#include <QMutex>
#include <QString>
#include <QStringList>
#include <QByteArray>
#include <QSemaphore>
#include <atomic>
#include <functional>
#include <vector>

class RemoteLink : public QThread
{
    Q_OBJECT
public:
    // a band scope frame of the server (protocol 3.0): the window of our view (micron_scope_view),
    // 'points' points from 'left' Hz, 'step' Hz apart, averaged by the server to 66.7 ms (15 a second); a point:
    // an 8-bit code, the level above the noise floor of the frame (value()), the floor in the
    // units of the device (1/24 dB)
    struct Scope
    {
        bool lna = false;
        int att = 0, rate = 0, points = 0, periodMs = 0, floorU = 0;
        int n = 192;                    // the fine codes -8 .. +16 dB (the step: the flags bits 4-5,
                                        // q 0..3 -> 192 / 48 / 24 / 12 codes), then 1 dB steps
        qint64 centre = 0;              // the band scope of the device
        double left = 0, step = 0;
        const quint8 *v = 0;
        // the level of point i in the units of the device (1/24 dB)
        float level(int i) const { const int c = v[i]; return floorU + 24.0f * (c < n ? -8.0f + c * 24.0f / n : 16.0f + (c - n)); }
    };
    // v398: a WB frame of the server (PROTOCOL.md "WB"; micron_wb:on,left,right,points): the
    // wideband bandscope swept by the server on its RX1, 'points' points from 'left' Hz, 'step' Hz
    // apart; a point: a code, 0 no data yet, else the level above 'floorDb' (value()); the levels
    // on the band scope's scale of the device without the label shift of the panorama
    struct Wb
    {
        bool bypass = false;
        int seq = 0, points = 0, rows = 0, fft = 0, parts = 0, passMs = 0;
        float floorDb = 0.0f;
        double left = 0, step = 0;
        const quint8 *v = 0;
        static double value(int c) { return c <= 192 ? -8.0 + (c - 1) / 8.0 : 16.0 + (c - 193); }
    };
    // the header of a WB frame (the link thread hands the whole frame on); false: not one
    static bool parseWb(const QByteArray &b, Wb *w);
    enum { ST_RX_AUDIO = 1, ST_TX_AUDIO = 2, ST_BAND_SCOPE = 100, ST_WB = 102, WB_HDR = 32, CODEC_OPUS = 1, AUDIO_HDR = 4, SCOPE_HDR = 32,
           SCOPE_VIEW = 8 };
    enum { TX_BITRATE = 16000 };        // the microphone, bit/s

    RemoteLink();
    ~RemoteLink();

    std::function<void(const float *, int)> onAudio48;                     // 48 kHz mono
    std::function<void(const Scope &)> onScope;
    std::function<void(const QByteArray &)> onWb;                          // v398: a WB frame
    std::function<void(const QString &, const QStringList &)> onCommand;    // name, args
    std::function<void(const QString &)> onLost;                            // the connection ended

    // connects, waits for "ready;" (or the error) at most timeoutMs; false: *err
    bool connectTo(const QString &host, int port, const QString &password, QString *err, int timeoutMs = 6000);
    void disconnectNow();
    bool isConnected() const { return connected.load(); }
    void send(const QString &commands);         // any thread
    // the microphone (the processed TX audio) at 48 kHz, the link thread (in step with the audio
    // of the server: one RX frame = 960 samples): -> 16 kHz -> Opus -> TX_AUDIO, 20 ms frames
    void sendMic48(const float *x, int n);
    void resetMic();

    // the rates of the last second, bytes / s; the round trip, ms (-1: not known)
    int rxRate() const { return rxBps.load(); }
    int txRate() const { return txBps.load(); }
    int rttMs() const { return rtt.load(); }
    QString serverInfo() const;                 // "server:" + "device:" lines of the server
    bool txAllowed() const { return txOk.load(); }  // the master password (or none needed)
    // the access (micron-server PROTOCOL.md, "Connecting"): 0 controls (receive only), 1 controls
    // and transmits, 2 watches (a public server, someone else in control: only our own view of
    // the band scope and the streams are sent, the rest of the commands stay here)
    int access() const { return accessKind.load(); }
    bool isViewer() const { return accessKind.load() == 2; }
    QString roleText() const;                   // the status: the role, the viewers, the session

    static bool opusAvailable(QString *err);
    // a blocking HTTPS GET (any thread; the relay: /_stations.json): the body of a 200 answer
    static bool httpsGet(const QString &host, const QString &path, QByteArray *body, QString *err, int timeoutMs = 6000);

protected:
    void run() override;

private:
    void handleText(const QString &t);
    void handleBinary(const QByteArray &b);
    QByteArray frame(int opcode, const QByteArray &payload);
    void interpolate(const float *in, int n, float *out);

    QString host, password;
    int port = 50001;
    std::atomic<bool> stopReq { false }, connected { false }, readyFlag { false };
    std::atomic<bool> gotReady { false }, txOk { false };
    std::atomic<int> authState { 0 };           // 0: none yet, 1: accepted
    std::atomic<int> accessKind { 0 }, viewersN { 0 };
    QString sessKind;                           // the session of a public server (infoMtx):
    int sessSec = 0, sessPos = 0;               // "control" / "wait" (-1 s: the owner controls)
    qint64 sessAt = 0;
    bool authSent = false;
    void checkReady();
    QString failReason;
    bool deflate = false;                       // permessage-deflate agreed (the server compresses)
    QSemaphore readySem;
    QMutex outMtx;
    QByteArray outQueue;                        // complete frames to write
    std::atomic<int> rxBps { 0 }, txBps { 0 }, rtt { -1 };
    mutable QMutex infoMtx;
    QString srvInfo, devInfo;
    void *dec = 0;                              // OpusDecoder
    void *enc = 0;                              // OpusEncoder (the microphone)
    std::vector<double> hdec;                   // 48 -> 16 kHz low pass (the same 144 taps)
    std::vector<float> dhist, mic16;
    int dpos = 0, dphase = 0;
    quint32 micNo = 0;
    // 16 -> 48 kHz: 144 taps, 3 phases
    std::vector<double> hp3;
    std::vector<float> ihist;
    int ipos = 0;
};

#endif
