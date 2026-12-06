/*
 * This file is part of MicronSDR, a modified version of ExpertSDR (GPL v3 or later).
 *
 * WbScope - the WB window: the wideband bandscope of the Micron-TRX, 0 .. 38.4 MHz, from the
 * second receiver (device RX1). A port of the WB window of AetherSDR
 * (https://github.com/ten9876/AetherSDR, GPL-3: src/gui/WidebandMonitorDialog.cpp, the Micron part,
 * builds 934 .. 943, and src/core/backends/micron/MicronTransport.cpp, setMicronWbRx1 / rx1Arm /
 * onRx1Captured) with its settings (the constants kMicronRx1*, fixed there by the operator):
 *   - RX1 at 768 kHz is tuned from part to part of the range shown (each part 768 kHz less 10 % at
 *     each edge, the centres on whole FFT bins); after a retune 1024 samples are dropped, then
 *     4 x FFT samples taken, windowed (Blackman-Harris, 4 terms), transformed and averaged in power;
 *   - the FFT size follows the zoom: 1024 for the whole range, in proportion inwards, 16384 at most,
 *     on 64-sample steps (any size: Bluestein when it is not a power of two);
 *   - the parts are put together on one grid DC .. 38.4 MHz (dBFS per bin, exponential average 1/2);
 *     a waterfall row per sweep of the range shown;
 *   - the USB transfer / read size is 4096 bytes while the window runs (MicronSDR: 1024), back to
 *     1024 when it closes; no wait for the echo of the frequency, the spectrum not reversed;
 *   - a part not captured in 500 ms is taken again (counted in the status line);
 *   - wheel: zoom around the pointer, drag (left or right button): pan, double-click: tune the
 *     receiver; Top / Bottom (dB) of the scale; BPF Bypass (UCP 38, off when the window closes).
 * v399: a pan, a zoom or a resize keeps the waterfall: its rows move to where their frequencies
 * are now (stretched or shrunk across; what they never covered is black until swept).
 * The look is the panorama's (v281): its spectrum (Lines: the line and the fill, Gradient: the
 * gradient fill) and its waterfall palette, followed while the window is open. No status line:
 * the canvas fills the window under the control row; why it does not sweep is in the title, the
 * pass statistics go to the log.
 * v398, the remote mode: the server sweeps its RX1 the same way (micron-server, PROTOCOL.md "WB")
 * and sends only the result: the window sends the range it shows and the width of its plot
 * (micron_wb:on,left,right,points; again on every change of the view or the size), the BPF Bypass
 * (micron_wb_bypass) and micron_wb:off when it closes; the frames (a level per point) go onto the
 * same grid, a waterfall row per sweep ended. One client has the WB of a server at a time: taken
 * by another one, the window says so in its title and asks again at the next change of the view.
 * The window closed: RX1 off, the USB size back, the bypass off, the buffers freed. The second
 * receiver of the program is the business of the main window (switched off while the window is
 * open, back as it was when it closes).
 */
#ifndef WBSCOPE_H
#define WBSCOPE_H

#include <QWidget>
#include <QImage>
#include <complex>
#include <vector>
#include <functional>

class MicronTrx;
class QCheckBox;
class QSpinBox;
class QLabel;
class QTimer;

// the look of the panorama the window follows: the spectrum (Lines: the line and the fill under it;
// Gradient: the fill from the top colour at the level to the bottom colour) and the waterfall palette
struct WbStyle
{
    QColor line, fill, top, bot;        // with their transparency
    bool gradient = false;
    int palette = 0;                    // WF_COLOR_MAPS index
    bool operator==(const WbStyle &o) const
    {
        return line == o.line && fill == o.fill && top == o.top && bot == o.bot && gradient == o.gradient
            && palette == o.palette;
    }
    bool operator!=(const WbStyle &o) const { return !(*this == o); }
};

// the trace and the waterfall (AetherSDR WidebandView)
class WbView : public QWidget
{
    Q_OBJECT
public:
    explicit WbView(QWidget *parent = 0);
    void setStyle(const WbStyle &st);
    // dB per bin, DC .. Nyquist on the bin grid binHz; addRow: a waterfall row (the end of a sweep).
    // The vector stays with the caller (it is read while painting); 0: no trace.
    void setTrace(const std::vector<float> *db, double binHz, bool addRow);
    void setNyquistHz(double hz);
    double viewLoHz() const { return vLo; }
    double viewHiHz() const { return vHi; }
    int plotWidth() const { return plotRect().width(); }   // v398: the points asked of the server
    void setView(double lo, double hi);
    void setLevels(float topDb, float bottomDb);
    void setMarkerHz(double hz);
    void clearWaterfall();

signals:
    void hoverInfo(const QString &text);
    void tuneRequested(double hz);
    void viewChanged();                 // a zoom step, the end of a drag
    void rangeShown(double loHz, double hiHz);  // v381: the range drawn (every paint where it changed)

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void leaveEvent(QEvent *) override;

private:
    QRect plotRect() const;
    QRect waterfallRect() const;
    double xToHz(int x) const;
    int hzToX(double hz) const;
    void addWaterfallRow();
    bool wfMap(int newW, QRectF *src, QRectF *dst) const;  // v399
    void fitWaterfall();                                    // v399
    void clampView();
    float levelAt(double hz) const;

    QRgb lutColor(float t) const;
    WbStyle style;
    QRgb lut[256];                      // the waterfall palette
    QImage fillImg;                     // the fill under the trace (ARGB, premultiplied)
    const std::vector<float> *db = 0;
    double binHz = 0.0;
    double vLo = 0.0, vHi = 38.4e6;
    double shownLo = -1.0, shownHi = -1.0;     // v381: the range last announced (rangeShown)
    double nyq = 38.4e6;
    float top = -20.0f, bottom = -130.0f;
    double markerHz = 0.0;
    QImage wf;
    double wfLo = 0.0, wfHi = 38.4e6;   // v399: the range the waterfall rows were drawn for
    bool dragging = false;
    Qt::MouseButton dragButton = Qt::NoButton;
    int dragX = 0;
    double dragLo = 0.0;
};

// a complex FFT of any size (radix 2; Bluestein when the size is not a power of two)
class WbFft
{
public:
    void init(int n);
    int size() const { return n; }
    void forward(std::complex<double> *x);     // in place, n values
    void release();
private:
    int n = 0, m = 0;
    bool pow2 = true;
    std::vector<std::complex<double> > tw;     // e^(-2 pi i k / m), k < m / 2
    std::vector<int> rev;
    std::vector<std::complex<double> > chirp, bf, work;
    void fft2(std::complex<double> *a, bool inverse);
};

class WbScope : public QWidget
{
    Q_OBJECT
public:
    struct Host
    {
        std::function<double()> markerHz;       // the receiver, device Hz (0: none)
        std::function<void(double)> tune;       // double-click: tune the receiver to this (device Hz)
        std::function<void(WbStyle &)> style;   // the look of the panorama now
        // the panorama's scale: its labels = the FPGA scale of the device + this (dB)
        std::function<float()> labelShift;
    };
    WbScope(MicronTrx *trx, const Host &h, QWidget *parent = 0);
    ~WbScope();

signals:
    void shown(bool on);                // the window opened / closed

protected:
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;
#ifdef Q_OS_WIN
    // v395: without the system frame (Frameless) the edges (6 px) size the window, as the floating
    // panorama (PanWindow); the size is kept with the geometry (WbScope/Geometry)
    bool nativeEvent(const QByteArray &type, void *message, qintptr *result) override;
#endif

private:
    void saveSettings();
    void pushEnable(bool on);           // the sweep of the range shown on / off
    void startSweep();
    void stopSweep();
    void arm();
    void onCaptured();
    void tick();
    bool deviceReady(QString *why) const;
    void gridFor(double binw);          // mPow / mDb on the bin grid binw (what is there carried over)
    // v398, the remote mode (the server sweeps): the view to the server (force: now, else only a
    // change, at most every 200 ms), its frames, its state (micron_wb:on / off)
    void remoteView(bool force);
    void onRemoteFrame(const QByteArray &f);
    void onRemoteState(bool on, const QString &why);

    MicronTrx *trx;
    Host host;
    WbView *view = 0;
    QSpinBox *topSpin = 0, *bottomSpin = 0;
    QCheckBox *bypassBox = 0;
    QLabel *info = 0;
    QLabel *range = 0;                  // v381: start, end and width of the view, kHz
    QString titleNote;                  // why it does not sweep (in the window title)
    QTimer *timer = 0;
    bool enabled = false;               // the window wants the sweep
    bool running = false;               // the sweep runs (RX1 is ours)
    bool bypassUsed = false;            // the bypass was switched on while open
    int ticks = 0;
    bool remote = false;                // v398: the running sweep is the server's
    QString remoteSent;                 // the last micron_wb:on
    qint64 remoteSentMs = 0;
    QString remoteRefused;              // why the server's WB is not ours (until the view changes)
    int remoteFrames = 0;

    // the sweep (MicronTransport, build 938 .. 943)
    struct Part { double lo, hi; qint64 centerHz; };
    std::vector<Part> parts;
    size_t idx = 0;
    int fftN = 0;
    double wsum = 1.0;
    WbFft fft;
    std::vector<double> win, pow;
    std::vector<std::complex<double> > buf;
    std::vector<float> capI, capQ;
    qint64 armMs = 0, passStartMs = 0, timeoutLogMs = 0, statLogMs = 0;
    quint64 lostAtPass = 0;
    int timeouts = 0;

    // the picture of the range (AetherSDR onMicronSegment)
    double mBinHz = 0.0;
    float lvlShift = 0.0f;              // the panorama's label shift in use (dB)
    std::vector<float> mPow, mDb;
    int mSegments = 0;
};

#endif // WBSCOPE_H
