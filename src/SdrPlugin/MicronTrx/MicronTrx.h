/*
 * MicronTrx - Micron-TRX DDC/DUC transceiver over USB (FTDI FT232H, synchronous FIFO).
 * Protocol: "Micron-TRX protocol description", version 1.0.5.
 * Model RX: the receiver SDR-Micron ("SDR-Micron protocol description" 1.1): the same FTDI start,
 * the same RX0 data packets (82 IQ pairs, 24 bit; its header: FW1 FW2 CLIP), but no SCP / UCP: its
 * control is one packet 'RX0' (enable, rate, frequency, attenuator); no RX1, TX0, codec, keyer,
 * PureSignal; its band scope (BS0) is not used. It runs at 192 kHz: the panorama frames are made here
 * from its IQ (192 kHz wide, FFT 2048, as the "half" frames of the TRX, ~47 frames / s), the receiver
 * gets them decimated to 48 kHz (a 128-tap low pass, every 4th sample).
 *
 * The FTDI D2XX library (ftd2xx.dll / libftd2xx.so) is loaded at run time,
 * so no FTDI headers or import libraries are needed to build the program.
 *
 * Threads:
 *   GUI thread   - open(), close(), setRx0Freq()
 *   own thread   - run(): reads USB, parses packets, fills the RX0 IQ ring
 *   audio thread - readRx0(): takes IQ samples for DttSP
 */

#ifndef MICRONTRX_H
#define MICRONTRX_H

#include <QThread>
#include <QMutex>
#include <QLibrary>
#include <QElapsedTimer>
#include <QString>
#include <atomic>
#include <vector>
#include <deque>
#include <cmath>

#include "IqRing.h"
#include "RemoteLink.h"

class MicronTrx : public QThread
{
    Q_OBJECT

public:
    explicit MicronTrx(QObject *parent = 0);
    ~MicronTrx();

    // the device: Micron-TRX (transceiver) or SDR-Micron (receiver); set before open()
    enum Model { TRX = 0, RX = 1 };
    void setModel(int m) { model = (m == RX) ? RX : TRX; }
    int  getModel() const { return model.load(); }
    bool hasTx() const { return model.load() == TRX; }

    // GUI thread
    bool open(QString *info);           // initialise the device (or resume it) and start RX0 at 48 kHz
    void pause();                       // stop RX0, keep the device open: the next open() is fast
    void close();                       // stop all streams and release the device
    bool isOpen() const { return hDev != 0; }
    void setRx0Freq(qint64 hz);         // RX0 DDC frequency, Hz
    // RX0 (receiver, audio) and BS0 (band scope centre) frequencies, Hz, one UCP
    void setFrequencies(qint64 rx0Hz, qint64 bs0Hz);

    // ---------- band scope (BS0) ----------
    // Rate codes: 0 = 48, 1 = 96, 2 = 192, 3 = 384, 4 = 768, 5 = 1536 kHz
    enum { BS0_RATES = 6, BS0_BINS = 4096 };
    void setBs0(qint64 centerHz, int rate);     // GUI thread: band scope centre and rate
    // GUI thread: frame period code, UCP byte 41: 0 = 100 ms, 1 = 50 ms, 2 = 25 ms
    // (at low rates the device is slower: 48 kHz ~92 ms, 96 kHz >= 50 ms, 192 kHz >= 28 ms)
    void setBs0Period(int code);
    static int bs0PeriodMs(int code) { return code <= 0 ? 100 : (code == 1 ? 50 : 25); }
    // Monotonic time, ms (the same clock in every thread and object)
    static qint64 monoMs() { QElapsedTimer t; t.start(); return t.msecsSinceReference(); }
    static int bs0SpanHz(int rate);             // band scope width, Hz
    // Bin values are in the FPGA scale: the noise floor stays at the same place at every
    // rate. True dBFS = value + bs0HonestOffsetDb(rate) (protocol: + 3 * rate).
    static float bs0HonestOffsetDb(int rate) { return 3.0f * rate; }

    // A complete frame with the settings it was made with
    struct Bs0Frame
    {
        std::vector<float> db;          // 4096 bins, low to high frequency, FPGA scale
        qint64  centerHz;
        int     rate;
        quint32 no;                     // frame counter, 0 = no frame yet
        qint64  timeMs;                 // when its last packet came (monoMs)
        bool    mirrored;               // negative centre: the device ran at |centre|, the bins
                                        // are reversed (mirror image) and centerHz is negative
        bool    half;                   // sent as 2048 bins (48 kHz at 50 ms); db[] still has
                                        // 4096 bins: every bin twice, so it is shifted by half
                                        // a 4096-bin: true centre = centerHz - span/8192
        int     att;                    // attenuator (UCP 34, dB) and LNA (UCP 36) the device
        bool    lna;                    // reported while the frame was made (-1 = not known yet)
        qint64  dueMs = 0;              // the remote mode: not handed out before this (monoMs)
    };
    // Oldest frame not taken yet (frames are queued, none is lost when the reader is
    // slower than the device); *lastNo = its number. Any thread.
    bool getBs0Frame(Bs0Frame *dst, quint32 *lastNo);
    // Last frame received at the given rate (for filling the screen while a new rate starts)
    bool getCachedBs0Frame(int rate, Bs0Frame *dst);

    // Audio thread: always writes 'count' samples to pI/pQ (zeros if no data).
    // Returns the number of real samples taken from the device.
    int readRx0(float *pI, float *pQ, int count);

    // RX0 ring: the wanted fill is 2 * block + margin (samples). The margin covers the USB
    // bursts (~580 samples every ~12 ms at 48 kHz) and the timing jitter of the PC: smaller =
    // less delay, too small = underruns (clicks). Any thread; the ring is filled again to the
    // new value at the next block (setRxMargin -> resync).
    void setRxMargin(int samples);
    int  rxMargin() const { return rxMarginSmp.load(); }
    int  rxFillSamples() const { return stFill.load(); }       // last fill seen by readRx0
    unsigned rxUnderrunsTotal() const { return stUnderrunsTotal.load(); }

    // ---------- RX1: second receiver (RX2 of the program) ----------
    // Enable/disable the RX1 stream (SCP byte 12). Any thread.
    void setRx1(bool on);
    // RX1 frequency, Hz (negative: mirrored, as for RX0). Any thread.
    void setRx1Freq(qint64 hz, bool send = true);   // send false: in the next UCP
    // Audio thread, call right after readRx0(): the RX1 samples produced by that call
    // (RX1 goes through the RX0 resampler in the same pass). Always writes 'count' samples.
    int readRx1(float *pI, float *pQ, int count);

    // ---------- WB: RX1 for the wideband bandscope window (WbScope) ----------
    // After AetherSDR (https://github.com/ten9876/AetherSDR, GPL-3, MicronUsb build 938: setRx1,
    // setRx1Freq, setUsbTransfer, armRx1Capture). While on, RX1 belongs to the window (the program
    // switches its second receiver off first): SCP byte 12 = 1, UCP 40 = the rate code, UCP 22..25
    // = the part being captured; the RX1 ring of the second receiver is not filled. Any thread.
    //   setWbRx1        on / off, the rate code (0..5, 4 = 768 kHz) and the USB transfer size used
    //                   while on (setUsbTransfer; off: 1024 again)
    //   setWbRx1Freq    UCP 22..25
    //   armRx1Capture   take 'count' RX1 samples, the first 'settle' of them dropped (right after a
    //                   retune); rx1Captured() then (reader thread), takeRx1Capture() hands them over
    //                   (I, Q as the device sends them, 1.0 = 0 dBFS)
    void setWbRx1(bool on, int rate, int usbBytes);
    bool wbRx1On() const { return wbOn.load(); }
    void setWbRx1Freq(qint64 hz);
    void armRx1Capture(qint64 freqHz, int settle, int count);
    void disarmRx1Capture();
    bool takeRx1Capture(std::vector<float> &i, std::vector<float> &q, qint64 *freqHz);
    quint64 rx1SeqLostTotal() const { return rx1SeqLost.load(); }
    // UCP 38: the receive band-pass filters bypassed (the BPF Bypass of the WB window). Until the
    // first call the default of the device stays. Any thread.
    void setBpfBypass(bool on);
    // the FTDI USB request size and the read size (bytes, 1024 .. 65536): set by the reader thread
    // before its next read. Any thread.
    void setUsbTransfer(int bytes);
    // the streams are on (started, not paused, not the remote mode)
    bool isStreaming() const { return hDev != 0 && running.load() && streaming.load() && !remoteOn.load(); }

    // ---------- TX0: transmitter (SSB/AM/FM/DIG; UCP 46 CW mode stays 0) ----------
    void setPcPtt(bool on);             // UCP 45: PTT from the PC. Any thread.
    void setTxFreq(qint64 hz, bool send = true);    // UCP 30..33. Any thread. send false: in the next UCP
    void setTxLevel(int level);         // UCP 37, 0..255. Any thread.
    // CW: UCP 46 = 1 (the device keys the transmitter from its key / paddle or from UCP 47; TX0
    // stays off, no IQ), UCP 47 = the key of the PC. While in CW every UCP of the device is
    // answered with ours (the key is sampled once per received UCP). Any thread.
    void setCwMode(bool on);
    struct KeyerSettings                // the keyer of the device (protocol names)
    {
        int  speed;                     // UCP 50: keyer speed, 10..63 WPM
        bool paddleSwap;                // UCP 51: paddle swap
        int  mode;                      // UCP 52: keyer mode, 0 straight key, 1 iambic A, 2 iambic B
        int  weight;                    // UCP 53: keyer weight, 33..66
        bool autoSpace;                 // UCP 54: keyer auto letter spacing
        int  sideToneLevel;             // UCP 55: side tone level, 0..255 (0 = off)
        int  sideToneFreq10;            // UCP 56: side tone frequency, tens of Hz, 40..100
        bool cwDemo;                    // UCP 57: CW demo (CW without RF)
        int  hangTime10;                // UCP 59: hang time, tens of ms, 1..100
    };
    void setKeyer(const KeyerSettings &k);  // Any thread.
    bool adcClipNow() const { return adcClip && running; }   // CLIP byte of the last RX0 packet. Any thread.
    int  outPowerByte() const { return outPwrRaw; }          // UCP 48 as received (bit 7 = decimal point)
    int  swrByte() const { return swrRaw; }                  // UCP 49 as received (SWR x 10)
    void setAttLna(int attDb, bool lna);    // UCP 34 attenuator 0..31 dB, UCP 36 LNA. Any thread.
    // Attenuator / LNA the device reports in its UCP (what it really uses) and since when
    // (monoMs); *att = -1 before the first UCP. Any thread.
    void attEcho(int *att, bool *lna, qint64 *sinceMs) const
    {
        int v = echoAttLna.load();
        *att = (v < 0) ? -1 : (v & 0xFF);
        *lna = (v >= 0) && (v & 0x100);
        *sinceMs = echoAttMs.load();
    }
    void setTxDelay(int ms);                // UCP 58 TX delay, 8..255 ms. Any thread.
    void setSpeaker(bool on);               // UCP 43 audio output: speaker (else headphones). Any thread.
    void setCwKey(bool on);
    void setTxActive(bool on);          // the program transmits: writeTx() data go to the device
    // Audio thread: TX IQ at the sound card rate (call after readRx0 in the same callback period)
    void writeTx(const float *pI, const float *pQ, int count);
    bool devicePtt() const { return devPtt; }
    // A ready packet to the device over the open connection (e.g. PIC, protocol 3.6);
    // false when the device is not open
    bool sendPacket(const QByteArray &p);

    // ---------- audio codec NAU8810 (SCP 15, CDA, CDC, CDR; protocol 2.1, 3.4, 3.5, 3.7) ----------
    // Board: the microphone on MIC+ (pin 20, no bias), the speaker BTL on SPKOUT+/- (pins 14/16),
    // I2S slave (Philips, 2 x 16 bit, 48 kHz), MCLK 12.288 MHz = 256 fs, the PLL off.
    // With the microphone or the speaker on, SCP byte 15 = 1 at the start (Start / resume), then
    // after 100 ms the registers are written (CDR packets, 8 writes at most, 20 ms apart: the
    // device needs ~15 ms per packet). CDR pair = the 2-wire bytes of the codec: (reg << 1 | D8),
    // D7..D0. Any thread.
    void setCodec(bool mic, bool spk, bool micBoost20);
    // speaker volume (the analog speaker gain, SPKGAIN): 0 = muted, 100 = +6 dB; 20 log10(pct / 100)
    // + 6 dB between (as the sound card slider). Written at most every 20 ms. Any thread.
    void setCodecVolume(int pct);
    // Test: the ADC data straight into the DAC inside the codec (R5 ADDAP): the microphone in the
    // speaker without the FPGA - shows whether the DAC / speaker part works. Any thread.
    void setCodecLoopback(bool on);
    // Test: the DAC takes the right I2S slot (R4 DACPHS) instead of the left one. Any thread.
    void setCodecDacRight(bool on);
    bool codecMicOn() const { return codecMicFlag.load(); }
    bool codecPending() const;          // the options changed while running: used at the next Start
    // The state for the Options page: 0 off, 1 checking (the CDR format is probed), 2 ready,
    // 3 no answer (the microphone data stay zero whatever is written); the CDR format found
    // (0 = A: reg << 1 | D8, 1 = B: reg, 2 = C: D8 << 7 | reg); the microphone level (CDC), dBFS
    enum { CODEC_ST_OFF, CODEC_ST_CHECK, CODEC_ST_READY, CODEC_ST_NOANSWER };
    int   codecState() const { return codecStateA.load(); }
    int   codecCdrFormat() const { return cdrFmtA.load(); }
    float codecMicDb() const { return micLevelDb.load(); }
    // ---- PureSignal (PsUnit does the rest). The device stamps every RX0 packet with the TX0
    // sample that was entering the transmitter when its first sample left the receiver (bytes
    // 13 SN, 14 k, 15 phase): the RX0 sample j is the feedback of the sent sample
    //   tau_j = N(SN, k) + 8 * phase / 1600 + j - D        (N: our own count of the sent samples)
    // While armed (PS on, transmitting, not CW): RX0 is tuned to the TX frequency, the attenuator
    // (UCP 34) is the PS one (automatic: the feedback peak held at -20 .. -10 dBFS), and every
    // usable packet (steady RF, a continuous stamp, no CLIP) goes into a ring with the sent
    // samples around it. Reader thread -> PsUnit thread (one producer, one consumer).
    struct PsRec {
        enum { XPRE = 48, XLEN = 160, NY = 82 };
        qint64 n;                       // N(SN, k): the sent sample at x[XPRE]
        double ph;                      // 8 * phase / 1600, TX samples
        float  x[2 * XLEN];             // the TX0 samples sent from N - XPRE (I, Q; 1.0 = full scale)
        float  y[2 * NY];               // the RX0 samples (I, Q as the device sends them; 1.0 = full scale)
    };
    void setPsArmed(bool on);           // any thread
    bool psArmed() const { return psArm.load(); }
    bool psPop(PsRec &r);               // the consumer (PsUnit thread)
    // the PS attenuator: automatic (from the feedback peak) or fixed; 0 .. 31 dB. Any thread.
    void setPsAtt(bool autoAtt, int db);
    int  psAttDb() const { return psAtt.load(); }
    // counters since the last call (PsUnit, the status / log)
    struct PsStat { int used, skipped, clip, nostamp, lost; float peakDb; int att; bool steady; };
    PsStat psStat();
    // the device counters of the speaker stream, UCP bytes 15 / 16 / 17 (-1: no UCP yet)
    int devUcpStat(int i) const { return i == 0 ? devUcp15.load() : i == 1 ? devUcp16.load() : devUcp17.load(); }
    // Audio thread: the speaker audio at the sound card rate (mono, 1.0 = 16-bit full scale), sent
    // as CDA at the device rate (paced by the RX0 samples, as TX0); nothing while the speaker is off
    void writeCodecSpk(const float *x, int count);
    // Audio thread: the microphone (CDC) at the sound card rate; always writes 'count' samples
    // (zeros while the microphone is off or not filled yet). Call it in every audio block, also
    // while receiving, so that the ring stays at its level. Returns the real samples.
    int readCodecMic(float *out, int count);

    // ---------- the remote mode: micron-server instead of the USB ----------
    // The server runs the device and the receiver; the program gets the audio (as RX0, through
    // the same resampler to the sound card clock) and the band scope frames, and its UCP to the
    // device are turned into the commands of the server (RX0, BS0, ATT, LNA). Set before open().
    void setRemote(const QString &host, int port, const QString &password);
    void clearRemote();                 // the next open() is the USB again
    bool remoteWanted() const { return remoteReq; }
    bool driverMissing() const { return d2xxMissing; }   // v326: ftd2xx not loaded at the last open
    bool isRemote() const { return remoteOn.load(); }
    // the remote mode: the S-meter calibration of the server (its "cal", dB) - the calibration of
    // the remote transceiver, used instead of the local one
    float remoteSmeterCal() const { return remoteCalDb.load(); }
    QString remoteStatus() const;       // the window title: the server, the data rates
    int remoteRxRate() const { return remote ? remote->rxRate() : 0; }     // bytes / s
    int remoteTxRate() const { return remote ? remote->txRate() : 0; }     // bytes / s
    int remoteRtt() const { return remote ? remote->rttMs() : -1; }        // ms, -1: not known
    bool remoteTxAllowed() const { return remoteOn && remote && remote->txAllowed(); }
    int remoteAccess() const { return remoteOn && remote ? remote->access() : 0; }   // RemoteLink::access
    void remoteResync();                // a viewer controls now: our state to the server again
    // v398: the remote transceiver runs (connected, the server's device on, Start): the WB window
    // asks the server for its sweep (micron_wb) then
    bool remoteRuns() const { return remoteOn.load() && running.load() && remote && remote->isConnected() && remoteDevOk.load(); }
    void remoteCommandOut(const QString &c) { if (remoteOn && remote) remote->send(c); }  // any thread
    // the band scope period the server sends (the waterfall speed: 100 / 50 / 25 ms; it averages
    // the frames of the device); any thread, kept for the next connection
    void setRemoteScopeMs(int ms);
    // the panorama quality of the remote mode (15 frames/s): 0 Low (512 points on the screen),
    // 1 Med (a point per pixel), 2 High (2048 points on the screen)
    void setRemoteQuality(int q);
    // the remote mode: the window the panorama shows (the device frequencies, Hz) and its width
    // in pixels; the server sends this window (and a margin), one point per pixel (protocol 3.0).
    // The GUI thread, every timer tick: only changes go out.
    void setRemoteView(double centerHz, double spanHz, int pixels);
    // v402: the period of the band scope frames the remote mode gives the panorama, ms (the server's
    // period, half of it when an interpolated frame goes between); 0 before the first frame
    int remoteFramePeriodMs() const { return remoteOn.load() ? remoteShownMs.load() : 0; }

signals:
    void rx1Captured();                 // the WB window: an RX1 capture is ready (reader thread)
    // v398, the remote mode: the WB of the server (micron_wb): a frame (RemoteLink::parseWb; the
    // link thread) and its state (micron_wb:on / micron_wb:off,<why>; an error of micron_wb: off)
    void remoteWb(QByteArray frame);
    void remoteWbState(bool on, QString why);
    void remoteCwBusy(bool on);         // the remote mode: the CW macro of the server sends / ended
    void remoteTxOff(QString why);      // the remote mode: the server ended our transmission
    // the remote mode: the FTX transmitter of the server (ftx_txarm / ftx_txerr / ftx_txon /
    // ftx_txoff; an error of ftx_tx comes as ftx_txerr)
    void remoteFtx(QString name, QStringList args);
    // the remote mode, a viewer: the state the controller set (vfo, modulation, rx_filter_band,
    // micron_att, micron_lna) for the main window to show (the link thread)
    void remoteFollow(QString name, QStringList args);
    void deviceInfo(QString);
    void devicePttChanged(bool);        // UCP 42 changed (reader thread)
    void linkState(bool up, QString info);  // connection to the device lost (reader thread)           // text for the window title (S/N, firmware)

protected:
    void run();

private:
    bool openRemote(QString *info);
    void closeRemote();
    void remoteWrite(const unsigned char *data, int len);
    void remoteAudio(const float *x, int n);
    void remoteScope(const RemoteLink::Scope &sc);
    void remoteCommand(const QString &name, const QStringList &args);
    RemoteLink *remote = 0;
    QString remoteHost, remotePass;
    int remotePort = 50001;
    bool remoteReq = false;
    std::atomic<bool> remoteOn{false};
    std::atomic<float> remoteCalDb{0.0f};
    std::atomic<int> remoteScopeMs{50};
    std::atomic<int> remoteQuality{0};
    std::atomic<int> remoteShownMs{0};  // v402: remoteFramePeriodMs
    QString remoteViewSent;             // the last micron_scope_view (the GUI thread)
    qint64 remoteViewAt = 0;
    Bs0Frame remotePrev;                // the last frame of the server (the link thread): the frame
                                        // between it and the next one is interpolated
    std::atomic<bool> remoteDevOk{true};
    QString remoteSent[8];              // the last commands per field (only changes go out)
    double remoteTxDc = 0.0, remoteTxPh = 0.0;  // the audio out of the WDSP output: AM DC, FM phase
    bool remoteTxPrefill = true;        // the link thread: the TX ring filled to TX_TARGET first
    unsigned remoteTxUnder = 0;
    int remoteSavedMargin = 1536;
    mutable QMutex remoteMtx;
    QString remoteErr;
    qint64 remoteErrMs = 0;

private:
    // ---------- FTDI D2XX, loaded dynamically ----------
    typedef void   *FT_HANDLE;
    typedef quint32 FT_STATUS;
#if defined(Q_OS_WIN) && !defined(Q_OS_WIN64)
#define MTRX_FTCALL __stdcall
#else
#define MTRX_FTCALL
#endif
    typedef FT_STATUS (MTRX_FTCALL *tOpenEx)(void *, quint32, FT_HANDLE *);
    typedef FT_STATUS (MTRX_FTCALL *tClose)(FT_HANDLE);
    typedef FT_STATUS (MTRX_FTCALL *tRead)(FT_HANDLE, void *, quint32, quint32 *);
    typedef FT_STATUS (MTRX_FTCALL *tWrite)(FT_HANDLE, void *, quint32, quint32 *);
    typedef FT_STATUS (MTRX_FTCALL *tSetBitMode)(FT_HANDLE, unsigned char, unsigned char);
    typedef FT_STATUS (MTRX_FTCALL *tSetTimeouts)(FT_HANDLE, quint32, quint32);
    typedef FT_STATUS (MTRX_FTCALL *tSetLatencyTimer)(FT_HANDLE, unsigned char);
    typedef FT_STATUS (MTRX_FTCALL *tSetUSBParameters)(FT_HANDLE, quint32, quint32);
    typedef FT_STATUS (MTRX_FTCALL *tGetQueueStatus)(FT_HANDLE, quint32 *);
    typedef FT_STATUS (MTRX_FTCALL *tPurge)(FT_HANDLE, quint32);
    typedef FT_STATUS (MTRX_FTCALL *tGetDeviceInfo)(FT_HANDLE, quint32 *, quint32 *, char *, char *, void *);

    QLibrary          ftLib;
    tOpenEx           ftOpenEx;
    tClose            ftClose;
    tRead             ftRead;
    tWrite            ftWrite;
    tSetBitMode       ftSetBitMode;
    tSetTimeouts      ftSetTimeouts;
    tSetLatencyTimer  ftSetLatencyTimer;
    tSetUSBParameters ftSetUSBParameters;
    tGetQueueStatus   ftGetQueueStatus;
    tPurge            ftPurge;
    tGetDeviceInfo    ftGetDeviceInfo;
    bool loadD2xx(QString *err);
    bool d2xxMissing = false;

    FT_HANDLE hDev;
    QMutex    ftMutex;                  // serialises all calls on hDev
    bool      usbWrite(const unsigned char *data, int len);

    // ---------- protocol ----------
    void sendScp(bool rx0);
    // the receiver model (SDR-Micron)
    std::atomic<int> model{TRX};
    void sendRxCtrl(bool enable);       // 'RX0' control: enable, 48 kHz, frequency, attenuator
    std::vector<float> rmBuf;           // reader thread: the last 2048 IQ samples (I, Q interleaved)
    std::vector<float> rmWin, rmRe, rmIm;
    int  rmFill = 0, rmNew = 0;
    float rmNorm = 0.0f;
    void rxModelSamples(const float *iq, int n, bool mirror);   // reader thread: FFT frames for the panorama
    QString rxFw;                       // SDR-Micron: the firmware version (FW1.FW2 of RX0)
    static const int RXM_RATE_CODE = 2; // SDR-Micron runs at 192 kHz (its rate code 2 = the BS0 rate code of 192 kHz)
    std::vector<float> rdTaps, rdHist;  // reader thread: the 192 -> 48 kHz decimator
    int  rdPos = 0, rdPhase = 0;
    int  rxModelDecimate(const float *iq, int n, float *out);
    void sendUcp();                     // send ctrl[] with our settings applied
    void parse();
    void onRx0(const unsigned char *p);
    void onRx1(const unsigned char *p);
    void sendTx0();                     // reader thread: TX0 packets paced by the RX0 samples
    void onUcp(const unsigned char *p);
    std::atomic<int> devUcp15{-1}, devUcp16{-1}, devUcp17{-1};   // CDA lost, buff error, parse errors
    // the send timing (the log, every 5 s): the longest pause between reads, the most packets
    // sent at once, the packets dropped after a stall (SEND_MAX_AHEAD)
    std::atomic<qint64> stMaxGapUs{0};
    std::atomic<int> stTxBurst{0}, stTxDropPk{0}, stCdaBurst{0}, stCdaDropPk{0};
    void onBs0(const unsigned char *p);
    void onCdc(const unsigned char *p);

    // ---------- audio codec ----------
    struct CodecStep
    {
        std::vector<std::pair<int, int> > w;    // (register, 9-bit value), 8 at most
        int  waitMs;                    // before the next packet (at least CODEC_GAP_MS)
        int  spkData;                   // after it: -1 as it was, 0 / 1 = the speaker data off / on
        bool scpOff;                    // after it: SCP byte 15 = 0 (the codec off)
        int  action;                    // probe: PROBE_* when the step is due (before its writes)
        int  fmt;                       // the CDR format of its writes
        CodecStep() : waitMs(0), spkData(-1), scpOff(false), action(0), fmt(0) {}
    };
    enum { CODEC_OFF, CODEC_START, CODEC_INIT, CODEC_READY, CODEC_PROBE };
    enum { PROBE_NONE, PROBE_MEASURE, PROBE_EVAL_ON, PROBE_EVAL_BOOST, PROBE_EVAL_OFF };
    // the microphone data (CDC) statistics, reader thread
    struct CdcStat
    {
        double n, sum, sumsq, nz, peak;
        CdcStat() { reset(); }
        void reset() { n = sum = sumsq = nz = peak = 0.0; }
        double acRms() const { if (n < 1) return 0.0; const double m = sum / n, v = sumsq / n - m * m; return v > 0 ? std::sqrt(v) : 0.0; }
        double nzFrac() const { return n < 1 ? 0.0 : nz / n; }
    };
    CdcStat cdcWin, cdcLog, cdcMeter;   // probe window, 5 s log, 0.5 s level meter
    double  probeOnRms, probeOnNz, probeBoostRms, probeBoostNz;
    std::vector<int> probeOrder;        // the formats still to try
    bool    probeNoAnswer;              // no format changed the CDC data
    bool    cdcArmed;                   // reader thread: the codec data were alive since it became ready
    long    cdcZeroRun;                 // reader thread: CDC samples in a row that were all zero
    qint64  codecReinitMs;              // the last set-up again by the watchdog
    bool    reinitNoProbe;              // the next set-up without the self-test (the watchdog)
    int     cdrGood;                    // the format that answered (first tried next time), -1 none
    int     cdrFmt;                     // the format in use (codecMutex)
    std::atomic<int> codecStateA, cdrFmtA;
    std::atomic<float> micLevelDb;
    std::atomic<float> cdaPeak;         // the largest |sample| sent in CDA since the last log
    void   codecProbeSteps(int fmt);    // codecMutex held
    static int cdrAddr(int fmt, int reg, int val, int *data);
    QMutex codecMutex;                  // guards everything below up to codecSteps
    bool   cMic, cSpk, cBoost, cLoop, cDacR;    // in use (taken at the start)
    bool   rMic = false, rSpk = false, rBoost = false;  // requested (the options), used at the next start
    void   codecApplyRequest();
    int    cVol;
    bool   cScpOn;                      // SCP byte 15 wanted
    bool   cdcSent;                     // SCP byte 15 last sent
    int    codecPhase;
    qint64 codecNextMs;
    bool   cfgDirty, boostDirty, volDirty, offReq, loopDirty, dacRDirty;
    bool   aMic, aSpk;                  // what the registers have now (codec ready)
    std::deque<CodecStep> codecSteps;
    void   codecTick();                 // reader thread: the next CDR packet when due
    void   codecInitSteps(int fmt);     // codecMutex held
    void   codecPowerDownNow();         // GUI thread (pause / close): mute, power down
    static int codecVolReg(int pct, bool mute);
    void   sendCdr(const std::vector<std::pair<int, int> > &w, int fmt);
    std::atomic<bool> codecMicFlag;     // the microphone ring is filled (CDC used)
    std::atomic<bool> codecSpkFlag;     // CDA packets are sent
    std::atomic<bool> spkDataOk;        // CDA carries the audio (else zeros): codec ready
    // speaker: audio thread -> reader thread (device rate), as TX0
    IqRing cdaRing;
    std::atomic<int> cdaCredit;
    std::atomic<int> cdaTarget;
    std::atomic<bool> cdaRestart;
    bool   cdaPrefill;                  // reader thread
    unsigned cdaSn;                     // reader thread
    double cdaPos, cdaErrLp;            // audio thread
    float  cdaLast;
    void   sendCda();                   // reader thread
    // microphone: reader thread -> audio thread (device rate), resampled in readCodecMic
    IqRing micRing;
    std::vector<float> micLb;           // audio thread: local buffer, micLb[0] = the oldest kept
    std::vector<float> micDq;           // audio thread: the unused second channel of the ring
    int    micLbLen;
    double micPos, micErrLp;
    bool   micPrefill;
    std::atomic<unsigned> stCdc, stCdaUnder, stMicUnder;

    // ---------- BS0 band scope ----------
    std::vector<unsigned char> bs0Raw;  // reader thread: frame being assembled (6144 bytes)
    int      bs0Sn;                     // reader thread: SN of the frame being assembled
    unsigned bs0Mask;                   // reader thread: packets received (bit = PN)
    bool     bs0Half;                   // reader thread: the frame being assembled has 2048 bins
    // Settings the device is really using, from its UCP (reader thread). After a change
    // the frame being assembled and the next complete one are dropped: they may have been
    // captured with the old settings.
    qint64   echoBs0Freq;
    int      echoBs0Rate;               // -1 = not known yet
    int      bs0SkipFrames;
    // Attenuator / LNA from the UCP of the device: a change drops frames as above (a frame
    // made across the change has no single level); every frame is tagged with them
    int      echoAtt;                   // reader thread, -1 = not known yet
    bool     echoLna;
    std::atomic<int>    echoAttLna;     // att | lna << 8, -1 = not known
    std::atomic<qint64> echoAttMs;      // when the device reported the current values
    QMutex   bs0Mutex;                  // guards bs0Last, bs0Cache, bs0FrameNo, bs0Queue
    std::deque<Bs0Frame> bs0Queue;      // complete frames not taken yet (max BS0_QUEUE_MAX)
    Bs0Frame bs0Last;
    Bs0Frame bs0Cache[BS0_RATES];
    quint32  bs0FrameNo;
    qint64   bs0Freq;                   // requested |centre|, guarded by ctrlMutex
    bool     bs0MirrorReq;              // requested centre < 0, guarded by ctrlMutex
    bool     echoBs0Mirror;             // reader thread: frames of the echoed centre are mirrored
    int      bs0Rate;                   // requested, guarded by ctrlMutex
    int      bs0Period;                 // requested period code (UCP 41), guarded by ctrlMutex

    std::vector<unsigned char> inBuf;   // reader thread only
    QMutex          ctrlMutex;          // guards ctrl[], gotDefaults, rx0Freq
    unsigned char   ctrl[64];           // UCP to device; defaults come from the first UCP of the device
    bool            gotDefaults;
    qint64          rx0Freq;            // |frequency|
    std::atomic<bool> rx0Mirror;        // frequency < 0: the device runs at |f|, Q is negated
    QString         devInfo;

    std::atomic<bool> running;
    // ---------- connection watchdog (reader thread) ----------
    // No data for LINK_TIMEOUT while the streams are on: the connection is closed, the reader
    // thread ends and the program stops (linkState); Start opens the device as the first time.
    std::atomic<bool> streaming;        // the streams are enabled (open / resume), not paused
    bool   initDevice(FT_HANDLE *ph, QString *info);
    void   linkLost();

    // ---------- RX0 samples ----------
    IqRing rx0Ring;
    // ---------- RX1 samples (second receiver) ----------
    IqRing rx1Ring;
    std::atomic<bool> rx1On;
    std::atomic<bool> rx1Mirror;
    std::atomic<bool> rx1Restart;       // audio thread: empty the ring and prefill again
    qint64 rx1Freq;                     // |frequency|, guarded by ctrlMutex
    std::vector<float> lb1I, lb1Q;      // audio thread: RX1 samples at the same positions as lbI/lbQ
    std::vector<float> rx1OutI, rx1OutQ;    // audio thread: RX1 output of the last readRx0()
    int    rx1OutN;
    int    rx1Phase;                    // audio thread: restart step (0 = empty the ring, 1 = wait)
    // ---------- WB (the wideband bandscope window) ----------
    std::atomic<bool> wbOn{false};
    int    wbRate = 4;                  // guarded by ctrlMutex: UCP 40 while on
    qint64 wbFreq = 0;                  // guarded by ctrlMutex: UCP 22..25 while on
    std::atomic<int> wbUsb{4096};       // the USB transfer size while on
    bool   bpfBypass = false;           // guarded by ctrlMutex, UCP 38
    bool   bpfSet = false;              // guarded by ctrlMutex: false = the device default stays
    std::atomic<int> usbXferReq{0};     // a new USB transfer / read size (0: no change asked)
    std::atomic<int> readChunk{1024};   // reader thread: bytes per FT_Read (READ_CHUNK)
    int    rx1LastSeq = -1;             // reader thread
    std::atomic<quint64> rx1SeqLost{0};
    QMutex capMutex;                    // guards the capture below
    std::atomic<bool> capArmedFlag{false};
    bool   capArmed = false, capReady = false;
    qint64 capFreq = 0;
    int    capSettle = 0, capSkipped = 0, capCount = 1;
    std::vector<float> capI, capQ;

    // ---------- TX0 ----------
    IqRing txRing;                      // audio thread -> reader thread, device rate
    std::atomic<bool> txActive;
    std::atomic<bool> txHold;           // TX ended, TX0 still on until UCP 42 drops
    std::atomic<qint64> txHoldSinceMs;
    void   endTxHold();
    std::atomic<bool> txRestart;        // audio thread: start the resampler again
    bool   txSendPrefill;               // reader thread: wait for TX_TARGET before sending data
    bool   pcPtt;                       // guarded by ctrlMutex
    std::atomic<bool> devPtt;           // UCP 42 as last received
    std::atomic<bool> cwMode;           // UCP 46
    std::atomic<bool> cwKey;            // UCP 47
    std::atomic<bool> adcClip;          // RX0 CLIP byte of the last packet
    // v384: TX0 enabled (SCP byte 14) only 1.5 s after the device is opened (as AetherSDR's MicronSDR
    // branch opens it: RX0 and BS0 only), or at once for a transmission; and when the CLIP of the
    // first seconds was seen (the log): since the open, ms
    std::atomic<qint64> tx0AtMs{0};
    std::atomic<bool> tx0On{false};
    qint64 openAtMs = 0;
    std::atomic<qint64> clipFirstMs{-1}, clipLastMs{-1};
    bool clipLogged = false;
    std::atomic<int> outPwrRaw, swrRaw; // UCP 48 / 49 of the last device UCP
    KeyerSettings keyer;                // guarded by ctrlMutex
    bool   keyerSet;                    // guarded by ctrlMutex: false = the device defaults stay
    int    attDb;                       // guarded by ctrlMutex, UCP 34
    bool   lnaOn;                       // guarded by ctrlMutex, UCP 36
    bool   attSet;                      // guarded by ctrlMutex: false = the device defaults stay
    int    txDelayMs;                   // guarded by ctrlMutex, UCP 58
    bool   txDelaySet;
    bool   spkOn;                       // guarded by ctrlMutex, UCP 43
    bool   spkSet;
    qint64 txFreq;                      // guarded by ctrlMutex
    int    txLevel;                     // guarded by ctrlMutex
    std::atomic<int> txCredit;          // device samples due to be sent (reader thread; reset on TX start)
    quint64 txSn;                       // reader thread: TX0 packets sent (SN = the low 8 bits)
    // ---- PureSignal (reader thread unless noted) ----
    enum { PS_HIST = 128, PS_RING = 64 };
    std::vector<float>  psHist;         // the samples of the last PS_HIST TX0 packets sent (I, Q)
    qint64 psHistN[PS_HIST];            // the packet number in each slot (-1: none)
    std::vector<PsRec>  psRing;
    std::atomic<unsigned> psWr{0}, psRd{0};
    std::atomic<bool> psArm{false};     // any thread
    std::atomic<bool> psAttAuto{true};
    std::atomic<int>  psAtt{20};        // dB
    bool   psOverride = false;          // ctrlMutex: the UCP carries the PS RX0 frequency / attenuator
    qint64 psPrevN = -1;                // the stamp of the last packet seen (continuity)
    int    psPrevPh = -1;
    int    psSkip = 0;                  // packets still to skip after a discontinuity
    qint64 psPttMs = 0;                 // devPtt on: the time (the steady RF from +UCP 58 + 6 ms)
    int    devTxDelayMs = 25;           // UCP 58 as the device reports it
    float  psPeakWin = 0.0f;            // the feedback peak of the current 100 ms window
    qint64 psPeakMs = 0;
    std::atomic<int> psStUsed{0}, psStSkip{0}, psStClip{0}, psStNoStamp{0}, psStLost{0};
    std::atomic<float> psStPeak{0.0f};
    std::atomic<bool> psSteadyNow{false};
    void psOnRx0(const unsigned char *p);
    void psStore(qint64 n, const float *iq);
    double txPos;                       // audio thread: resampler position
    float  txLastI, txLastQ;
    double txErrLp;
    std::atomic<unsigned> stTxUnderruns;
    int    lastSeq;                     // reader thread only
    std::atomic<bool> seqReset;         // ask the reader to restart sequence checking

    // ---------- adaptive resampler (audio thread only) ----------
    // The device and the sound card have independent 48 kHz clocks. Samples are
    // resampled with a variable ratio (input samples per output sample, ~1.0) by a
    // polyphase windowed-sinc interpolator; a PI loop on the buffer fill sets the ratio.
    void   resetResampler();
    std::vector<float> firTab;          // (PHASES + 1) x TAPS
    std::vector<float> firDiff;         // firTab[p+1] - firTab[p]
    std::vector<float> lbI, lbQ;        // local input buffer with filter history
    int    lbLen;                       // valid samples in lbI/lbQ
    double rsPos;                       // position of the next output sample in lb
    double rsRatio;                     // current ratio
    double rsInteg;                     // integral term = clock mismatch estimate
    double rsErrLp;                     // low-passed fill error, samples
    double rsErrLp2;                    // second low-pass stage
    double rsTargetAdj;                 // target correction set at the end of acquisition
    std::atomic<qint64> lastArrivalUs;  // time of the last USB data, written by the reader thread
    std::atomic<unsigned> totalIn;      // RX0 samples received (wraps), written by the reader thread

    // Acquisition: right after the start the clock mismatch is measured as the slope of
    // "samples received" vs "samples played" (least squares over RS_ACQ_TIME) and loaded
    // into the loop. The loop then removes the rest slowly.
    bool     acqActive;
    unsigned acqIn0;
    double   acqVirt0;
    double   acqOut;                    // output samples since the start of acquisition
    double   acqN, acqSx, acqSy, acqSxx, acqSxy;
    bool   prefilling;

    // statistics (printed by the reader thread every 5 s)
    std::atomic<unsigned> stRx0Packets, stSeqLost, stLostSync, stRingFull, stUnderruns, stDropped, stClip;
    std::atomic<float>    stPpm;        // (ratio - 1) * 1e6
    std::atomic<int>      stFill, stTarget;
    std::atomic<unsigned> stUnderrunsTotal{0};      // since the program start (for the Options page)
    std::atomic<int>      rxMarginSmp{1536};        // see setRxMargin()
    std::atomic<bool>     rxResync{false};          // GUI -> audio thread: prefill to the new target
    std::atomic<unsigned> stBs0Frames, stBs0Broken, stBs0Skipped;
    std::atomic<float>    stAcqPpm;     // result of the last acquisition
    std::atomic<bool>     stAcqNew;
};

#endif // MICRONTRX_H
