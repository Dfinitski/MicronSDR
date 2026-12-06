/*
 * This file is part of MicronSDR, a modified version of ExpertSDR (GPL v3 or later).
 *
 * WbScope - the WB window (see WbScope.h). After AetherSDR (https://github.com/ten9876/AetherSDR,
 * GPL-3): src/gui/WidebandMonitorDialog.cpp and src/core/backends/micron/MicronTransport.cpp.
 */
#include "WbScope.h"
#include "SdrPlugin/MicronTrx/MicronTrx.h"
#include "WfColorMaps.h"
#include "SdrPlugin/MicronTrx/RemoteLink.h"

#include <QCheckBox>
#include <QDir>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QSettings>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStyle>
#include <QStyleOptionSpinBox>
#include <QTimer>
#include <QVBoxLayout>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif
#include <QWheelEvent>
#include <QDebug>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

const double kPi = 3.14159265358979323846;
const int kAxisH = 18;                      // frequency labels under the trace
const int kLeftW = 46;                      // dB labels
// The Micron's ADC runs at 76.8 MHz
const double kMicronNyquistHz = 38.4e6;
// AetherSDR build 940 (the operator, after trying the fields of build 938: "rate 768k, FFT 1024,
// Settle 1024, FFTs 4, Edge cut 10 %, USB 4k, Echo off, Reverse off, Average 2 - fix them as
// constants; every zoom x2 doubles the FFT, up to 16384; smoothly"):
const int kRx1Rate = 4;                     // 768 kHz (UCP 40)
const int kRx1FftMin = 1024;                // at the whole range shown
const int kRx1FftMax = 16384;               // from 1/16 of it inwards
const int kRx1Settle = 1024;                // samples after a retune
const int kRx1Ffts = 4;                     // FFTs averaged per part
const int kRx1CutPct = 10;                  // each part's edges, % per side
const int kRx1UsbBytes = 4096;              // FTDI transfer / read size
const int kAverage = 2;                     // the window's average (power, exponential)
const qint64 kRx1TimeoutMs = 500;           // no capture this long: the part taken again

// The FFT size for the range shown: in proportion to the zoom (the whole range: 1024; half of
// it: 2048 ...; 16384 at most), on 64-sample steps
int rx1FftFor(double viewSpanHz)
{
    if (!(viewSpanHz > 0.0))
        return kRx1FftMin;
    const double n = kRx1FftMin * kMicronNyquistHz / viewSpanHz;
    const int r = (int)std::lround(n / 64.0) * 64;
    return std::min(std::max(r, kRx1FftMin), kRx1FftMax);
}

struct HamBand { double lo, hi; };
const HamBand kHamBands[] = {
    {1.8e6, 2.0e6},   {3.5e6, 4.0e6},     {5.06e6, 5.45e6},   {7.0e6, 7.3e6},
    {10.1e6, 10.15e6}, {14.0e6, 14.35e6}, {18.068e6, 18.168e6}, {21.0e6, 21.45e6},
    {24.89e6, 24.99e6}, {28.0e6, 29.7e6}};

QString mhzText(double hz)
{
    return QString("%1 MHz").arg(hz / 1.0e6, 0, 'f', 3);
}

int evX(const QMouseEvent *e)
{
    return int(e->position().x());
}

int evX(const QWheelEvent *e)
{
    return int(e->position().x());
}

QSettings *wbIni()
{
    static QSettings s(QDir::homePath() + "/MicronSDR/Options.ini", QSettings::IniFormat);
    return &s;
}

} // namespace

// ---------------------------------------------------------------------------------------------
// WbView (AetherSDR WidebandView)
// ---------------------------------------------------------------------------------------------

WbView::WbView(QWidget *parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    setMinimumSize(600, 360);
    setCursor(Qt::CrossCursor);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setContextMenuPolicy(Qt::PreventContextMenu);   // the right button drags
    WbStyle st;
    st.line = QColor(0, 200, 255);
    st.fill = QColor(0, 200, 255, 70);
    st.palette = WF_COLOR_MAP_COUNT - 1;
    style.palette = -1;
    setStyle(st);
}

// the panorama's look: the colours and the palette table (as Panarama::buildWfLut: the control
// points spread evenly, linear between them)
void WbView::setStyle(const WbStyle &st)
{
    if (st == style)
        return;
    const bool newPal = st.palette != style.palette;
    style = st;
    if (newPal)
    {
        const WfColorMap &cm = WF_COLOR_MAPS[std::min(std::max(st.palette, 0), WF_COLOR_MAP_COUNT - 1)];
        for (int i = 0; i < 256; ++i)
        {
            const double pos = double(i) / 255.0 * (cm.count - 1);
            const int a = std::min(std::max(int(std::floor(pos)), 0), cm.count - 1);
            const int b = std::min(a + 1, cm.count - 1);
            const double t = pos - a;
            int c[3];
            for (int k = 0; k < 3; ++k)
            {
                const int sh = 16 - 8 * k;
                const double va = (cm.rgb[a] >> sh) & 0xFF, vb = (cm.rgb[b] >> sh) & 0xFF;
                c[k] = int(std::lround(va + (vb - va) * t));
            }
            lut[i] = qRgb(c[0], c[1], c[2]);
        }
    }
    update();
}

QRgb WbView::lutColor(float t) const
{
    t = std::min(std::max(t, 0.0f), 1.0f);
    return lut[int(t * 255.0f + 0.5f)];
}

QRect WbView::plotRect() const
{
    const int h = height() - kAxisH;
    return QRect(kLeftW, 0, width() - kLeftW, std::max(40, h * 55 / 100));
}

QRect WbView::waterfallRect() const
{
    const QRect p = plotRect();
    const int t = p.bottom() + 1 + kAxisH;
    return QRect(kLeftW, t, width() - kLeftW, std::max(1, height() - t));
}

double WbView::xToHz(int x) const
{
    const QRect p = plotRect();
    const double t = double(x - p.left()) / std::max(1, p.width() - 1);
    return vLo + t * (vHi - vLo);
}

int WbView::hzToX(double hz) const
{
    const QRect p = plotRect();
    return p.left() + int(std::lround((hz - vLo) / (vHi - vLo) * (p.width() - 1)));
}

float WbView::levelAt(double hz) const
{
    if (!db || db->empty() || binHz <= 0.0)
        return bottom;
    const int b = std::min(std::max(int(std::lround(hz / binHz)), 0), int(db->size()) - 1);
    return (*db)[size_t(b)];
}

void WbView::clampView()
{
    const double minSpan = 200e3;
    const double span = std::min(std::max(vHi - vLo, minSpan), nyq);
    const double lo = std::min(std::max(vLo, 0.0), nyq - span);
    vLo = lo;
    vHi = lo + span;
}

void WbView::setView(double lo, double hi)
{
    vLo = lo;
    vHi = hi;
    clampView();
    update();                           // v399: the waterfall follows (wfMap), not cleared
}

void WbView::setTrace(const std::vector<float> *d, double bin, bool addRow)
{
    db = d;
    binHz = bin;
    if (addRow)
        addWaterfallRow();
    update();
}

void WbView::setNyquistHz(double hz)
{
    if (!(hz > 0.0) || hz == nyq)
        return;
    nyq = hz;
    vLo = 0.0;
    vHi = hz;
    db = 0;
    binHz = 0.0;
    clearWaterfall();
}

void WbView::setLevels(float topDb, float bottomDb)
{
    top = topDb;
    bottom = std::min(bottomDb, topDb - 10.0f);
    update();
}

void WbView::setMarkerHz(double hz)
{
    if (hz == markerHz)
        return;
    markerHz = hz;
    update();
}

void WbView::clearWaterfall()
{
    const QRect w = waterfallRect();
    wf = QImage(std::max(1, w.width()), std::max(1, w.height()), QImage::Format_RGB32);
    wf.fill(Qt::black);
    wfLo = vLo;
    wfHi = vHi;
    update();
}

// v399: the waterfall is kept through a pan, a zoom and a resize: its rows were drawn for the
// range wfLo .. wfHi; the part of it inside the range shown now goes where those frequencies are
// now (stretched or shrunk across, the rows as they were; what it never covered stays black).
// src: that part of the image, dst: where it goes in an image newW wide. false: nothing in view.
bool WbView::wfMap(int newW, QRectF *src, QRectF *dst) const
{
    if (wf.isNull() || !(wfHi > wfLo) || !(vHi > vLo) || newW <= 0)
        return false;
    const double a = std::max(wfLo, vLo), b = std::min(wfHi, vHi);
    if (!(b > a))
        return false;
    const double ow = wf.width();
    const double sx0 = (a - wfLo) / (wfHi - wfLo) * ow, sx1 = (b - wfLo) / (wfHi - wfLo) * ow;
    const double dx0 = (a - vLo) / (vHi - vLo) * newW, dx1 = (b - vLo) / (vHi - vLo) * newW;
    *src = QRectF(sx0, 0.0, std::max(sx1 - sx0, 1e-3), wf.height());
    *dst = QRectF(dx0, 0.0, std::max(dx1 - dx0, 1e-3), wf.height());
    return true;
}

// v399: the image redrawn for the range shown and the size now (before a new row goes in)
void WbView::fitWaterfall()
{
    const QRect w = waterfallRect();
    const int nw = std::max(1, w.width()), nh = std::max(1, w.height());
    if (!wf.isNull() && wf.width() == nw && wf.height() == nh && wfLo == vLo && wfHi == vHi)
        return;
    QImage n(nw, nh, QImage::Format_RGB32);
    n.fill(Qt::black);
    QRectF src, dst;
    if (wfMap(nw, &src, &dst))
    {
        QPainter p(&n);
        p.drawImage(dst, wf, src);      // nearest: the rows stay sharp
    }
    wf = n;
    wfLo = vLo;
    wfHi = vHi;
}

void WbView::addWaterfallRow()
{
    if (!db || db->empty() || binHz <= 0.0)
        return;
    fitWaterfall();
    const int w = wf.width();
    const int h = wf.height();
    if (h > 1)
    {
        const int bpl = int(wf.bytesPerLine());
        uchar *bits = wf.bits();
        std::memmove(bits + bpl, bits, size_t(bpl) * size_t(h - 1));
    }
    QRgb *row = reinterpret_cast<QRgb *>(wf.scanLine(0));
    const float range = std::max(1.0f, top - bottom);
    const int nb = int(db->size());
    for (int x = 0; x < w; ++x)
    {
        const double hz0 = vLo + (vHi - vLo) * double(x) / w;
        const double hz1 = vLo + (vHi - vLo) * double(x + 1) / w;
        int b0 = int(hz0 / binHz), b1 = std::max(b0 + 1, int(hz1 / binHz));
        b0 = std::min(std::max(b0, 0), nb - 1);
        b1 = std::min(std::max(b1, b0 + 1), nb);
        float v = -1000.0f;
        for (int b = b0; b < b1; ++b)
            v = std::max(v, (*db)[size_t(b)]);
        row[x] = lutColor((v - bottom) / range);
    }
}

void WbView::resizeEvent(QResizeEvent *e)
{
    QWidget::resizeEvent(e);
    if (wf.isNull())
        clearWaterfall();
    else
        update();                       // v399: kept, fitted to the new size (paint / fitWaterfall)
}

void WbView::paintEvent(QPaintEvent *)
{
    // v381: the range shown, for the start / end / width line of the window (during a drag too)
    if (vLo != shownLo || vHi != shownHi)
    {
        shownLo = vLo;
        shownHi = vHi;
        emit rangeShown(vLo, vHi);
    }
    QPainter p(this);
    p.fillRect(rect(), QColor(10, 14, 20));
    const QRect pr = plotRect();
    p.fillRect(pr, QColor(4, 8, 14));

    // amateur bands, shaded
    for (const HamBand &b : kHamBands)
    {
        if (b.hi < vLo || b.lo > vHi)
            continue;
        const int x0 = std::max(pr.left(), hzToX(b.lo));
        const int x1 = std::min(pr.right(), std::max(x0 + 1, hzToX(b.hi)));
        p.fillRect(QRect(x0, pr.top(), x1 - x0 + 1, pr.height()), QColor(30, 60, 40, 140));
    }

    // dB grid
    QFont f = font();
    f.setPixelSize(10);
    p.setFont(f);
    const float range = std::max(1.0f, top - bottom);
    const int stepDb = range > 80 ? 20 : 10;
    for (int d = int(std::ceil(bottom / stepDb)) * stepDb; d <= top; d += stepDb)
    {
        const int y = pr.top() + int((top - d) / range * (pr.height() - 1));
        p.setPen(QColor(40, 50, 62));
        p.drawLine(pr.left(), y, pr.right(), y);
        p.setPen(QColor(140, 155, 170));
        p.drawText(QRect(0, y - 7, kLeftW - 4, 14), Qt::AlignRight | Qt::AlignVCenter, QString::number(d));
    }

    // frequency grid
    const double span = vHi - vLo;
    const double steps[] = {50e3, 100e3, 250e3, 500e3, 1e6, 2e6, 5e6, 10e6};
    double step = 10e6;
    for (double s : steps)
        if (span / s <= 14)
        {
            step = s;
            break;
        }
    for (double hz = std::ceil(vLo / step) * step; hz <= vHi; hz += step)
    {
        const int x = hzToX(hz);
        p.setPen(QColor(40, 50, 62));
        p.drawLine(x, pr.top(), x, pr.bottom());
        p.setPen(QColor(140, 155, 170));
        const QString t = step >= 1e6 ? QString::number(hz / 1e6, 'f', 0)
                                      : QString::number(hz / 1e6, 'f', step >= 100e3 ? 1 : 2);
        p.drawText(QRect(x - 30, pr.bottom() + 2, 60, kAxisH - 2), Qt::AlignCenter, t);
    }

    // the spectrum as on the panorama: the peak of the bins under each pixel; Lines: the fill
    // under it and the line, Gradient: the fill from the top colour (at the level) to the bottom
    // colour (at the bottom of the scale) in every column
    if (db && !db->empty() && binHz > 0.0 && pr.width() > 0 && pr.height() > 0)
    {
        const int nb = int(db->size());
        const int w = pr.width(), h = pr.height();
        std::vector<int> ys((size_t)w);
        QPolygonF poly;
        poly.reserve(w);
        for (int i = 0; i < w; ++i)
        {
            const int x = pr.left() + i;
            const double hz0 = xToHz(x);
            const double hz1 = xToHz(x + 1);
            const int b0 = std::min(std::max(int(hz0 / binHz), 0), nb - 1);
            const int b1 = std::min(std::max(std::max(b0 + 1, int(hz1 / binHz)), b0 + 1), nb);
            float v = -1000.0f;
            for (int b = b0; b < b1; ++b)
                v = std::max(v, (*db)[size_t(b)]);
            const double y = (top - std::min(std::max(v, bottom), top)) / range * (h - 1);
            ys[size_t(i)] = int(std::lround(y));
            poly << QPointF(x + 0.5, pr.top() + y + 0.5);
        }
        if (fillImg.width() != w || fillImg.height() != h)
            fillImg = QImage(w, h, QImage::Format_ARGB32_Premultiplied);
        fillImg.fill(Qt::transparent);
        auto premul = [](const QColor &c) {
            return qPremultiply(qRgba(c.red(), c.green(), c.blue(), c.alpha()));
        };
        const QRgb flat = premul(style.fill);
        const QColor ct = style.top, cb = style.bot;
        for (int i = 0; i < w; ++i)
        {
            const int y0 = std::min(std::max(ys[size_t(i)], 0), h - 1);
            const int len = h - 1 - y0;
            for (int y = y0; y < h; ++y)
            {
                QRgb c = flat;
                if (style.gradient)
                {
                    const double t = len > 0 ? double(y - y0) / len : 0.0;     // 0 at the level
                    auto mix = [t](int a, int b) { return int(a + (b - a) * t + 0.5); };
                    c = qPremultiply(qRgba(mix(ct.red(), cb.red()), mix(ct.green(), cb.green()),
                                           mix(ct.blue(), cb.blue()), mix(ct.alpha(), cb.alpha())));
                }
                reinterpret_cast<QRgb *>(fillImg.scanLine(y))[i] = c;
            }
        }
        p.drawImage(pr.topLeft(), fillImg);
        if (!style.gradient)
        {
            p.setPen(QPen(style.line, 1.0));
            p.drawPolyline(poly);
        }
    }

    // the receiver
    if (markerHz > vLo && markerHz < vHi)
    {
        const int x = hzToX(markerHz);
        p.setPen(QPen(QColor(255, 70, 70), 1));
        p.drawLine(x, pr.top(), x, pr.bottom());
        p.drawLine(x, waterfallRect().top(), x, waterfallRect().top() + 6);
    }

    // v399: drawn where its frequencies are now (a drag, a zoom, a resize before the next row)
    const QRect wr = waterfallRect();
    QRectF src, dst;
    if (!wf.isNull() && wf.width() == wr.width() && wfLo == vLo && wfHi == vHi)
        p.drawImage(wr.topLeft(), wf);
    else if (wfMap(wr.width(), &src, &dst))
    {
        p.save();
        p.setClipRect(wr);
        p.fillRect(wr, Qt::black);
        p.drawImage(dst.translated(wr.topLeft()), wf, src);
        p.restore();
    }
    else
        p.fillRect(wr, Qt::black);
}

void WbView::mouseMoveEvent(QMouseEvent *e)
{
    const int x = evX(e);
    if (dragging)
    {
        const QRect pr = plotRect();
        const double hzPerPx = (vHi - vLo) / std::max(1, pr.width());
        const double span = vHi - vLo;
        vLo = dragLo - (x - dragX) * hzPerPx;
        vHi = vLo + span;
        clampView();
        update();
        return;
    }
    if (x >= kLeftW)
    {
        // v381: the level of the cursor's place on the dB scale of the spectrum (was the trace's level
        // at that frequency); over the waterfall the frequency alone
        const double hz = xToHz(x);
        const QRect pr = plotRect();
        const int y = int(e->position().y());
        if (y >= pr.top() && y <= pr.bottom())
        {
            const double db = top - double(y - pr.top()) / std::max(1, pr.height() - 1) * std::max(1.0f, top - bottom);
            emit hoverInfo(QString("%1   %2 dBFS").arg(mhzText(hz)).arg(db, 0, 'f', 1));
        }
        else
            emit hoverInfo(mhzText(hz));
    }
}

void WbView::mousePressEvent(QMouseEvent *e)
{
    // the zoomed view drags with the left or the right button, as the panorama does
    if (!dragging && (e->button() == Qt::LeftButton || e->button() == Qt::RightButton))
    {
        dragging = true;
        dragButton = e->button();
        dragX = evX(e);
        dragLo = vLo;
    }
}

void WbView::mouseReleaseEvent(QMouseEvent *e)
{
    if (dragging && e->button() == dragButton)
    {
        dragging = false;
        dragButton = Qt::NoButton;
        if (std::abs(evX(e) - dragX) > 2)
            emit viewChanged();         // v399: the waterfall kept (it moves with the view)
    }
}

void WbView::mouseDoubleClickEvent(QMouseEvent *e)
{
    dragging = false;
    const int x = evX(e);
    if (x >= kLeftW)
        emit tuneRequested(xToHz(x));
}

void WbView::wheelEvent(QWheelEvent *e)
{
    const int x = evX(e);
    const double anchor = xToHz(std::max(x, kLeftW));
    const double factor = e->angleDelta().y() > 0 ? 0.8 : 1.25;
    vLo = anchor - (anchor - vLo) * factor;
    vHi = anchor + (vHi - anchor) * factor;
    clampView();
    update();                           // v399: the waterfall kept (stretched / shrunk)
    emit viewChanged();
}

void WbView::leaveEvent(QEvent *)
{
    emit hoverInfo(QString());
}

// ---------------------------------------------------------------------------------------------
// WbFft
// ---------------------------------------------------------------------------------------------

void WbFft::init(int size)
{
    n = size;
    pow2 = n > 0 && (n & (n - 1)) == 0;
    m = 1;
    while (m < (pow2 ? n : 2 * n - 1))
        m <<= 1;
    tw.resize(size_t(m / 2));
    for (int k = 0; k < m / 2; ++k)
        tw[size_t(k)] = std::polar(1.0, -2.0 * kPi * k / m);
    int bits = 0;
    while ((1 << bits) < m)
        ++bits;
    rev.resize(size_t(m));
    for (int i = 0; i < m; ++i)
    {
        int r = 0;
        for (int b = 0; b < bits; ++b)
            if (i & (1 << b))
                r |= 1 << (bits - 1 - b);
        rev[size_t(i)] = r;
    }
    if (pow2)
    {
        std::vector<std::complex<double> >().swap(chirp);
        std::vector<std::complex<double> >().swap(bf);
        std::vector<std::complex<double> >().swap(work);
        return;
    }
    // Bluestein: X_k = w_k * sum_j (x_j w_j) conj(w_(k - j)), w_j = e^(-pi i j^2 / n)
    chirp.resize(size_t(n));
    for (int j = 0; j < n; ++j)
    {
        const long long j2 = ((long long)j * j) % (2LL * n);   // exact angle for large j
        chirp[size_t(j)] = std::polar(1.0, -kPi * double(j2) / n);
    }
    bf.assign(size_t(m), std::complex<double>(0.0, 0.0));
    bf[0] = std::conj(chirp[0]);
    for (int j = 1; j < n; ++j)
        bf[size_t(j)] = bf[size_t(m - j)] = std::conj(chirp[size_t(j)]);
    fft2(bf.data(), false);
    work.resize(size_t(m));
}

void WbFft::release()
{
    n = m = 0;
    std::vector<std::complex<double> >().swap(tw);
    std::vector<int>().swap(rev);
    std::vector<std::complex<double> >().swap(chirp);
    std::vector<std::complex<double> >().swap(bf);
    std::vector<std::complex<double> >().swap(work);
}

void WbFft::fft2(std::complex<double> *a, bool inverse)
{
    for (int i = 0; i < m; ++i)
    {
        const int r = rev[size_t(i)];
        if (r > i)
            std::swap(a[i], a[r]);
    }
    for (int len = 2; len <= m; len <<= 1)
    {
        const int half = len >> 1, stride = m / len;
        for (int i = 0; i < m; i += len)
            for (int j = 0; j < half; ++j)
            {
                std::complex<double> w = tw[size_t(j * stride)];
                if (inverse)
                    w = std::conj(w);
                const std::complex<double> t = a[i + j + half] * w;
                a[i + j + half] = a[i + j] - t;
                a[i + j] += t;
            }
    }
    if (inverse)
    {
        const double s = 1.0 / m;
        for (int i = 0; i < m; ++i)
            a[i] *= s;
    }
}

void WbFft::forward(std::complex<double> *x)
{
    if (n <= 0)
        return;
    if (pow2)
    {
        fft2(x, false);
        return;
    }
    for (int j = 0; j < n; ++j)
        work[size_t(j)] = x[j] * chirp[size_t(j)];
    std::fill(work.begin() + n, work.end(), std::complex<double>(0.0, 0.0));
    fft2(work.data(), false);
    for (int k = 0; k < m; ++k)
        work[size_t(k)] *= bf[size_t(k)];
    fft2(work.data(), true);
    for (int k = 0; k < n; ++k)
        x[k] = work[size_t(k)] * chirp[size_t(k)];
}

// ---------------------------------------------------------------------------------------------
// WbScope (AetherSDR WidebandMonitorDialog, the Micron part, and MicronTransport's RX1 sweep)
// ---------------------------------------------------------------------------------------------

WbScope::WbScope(MicronTrx *t, const Host &h, QWidget *parent)
    : QWidget(parent, Qt::Window), trx(t), host(h)
{
    // an owned window: always above the main window, the main window stays usable
    setWindowTitle("WB - wideband bandscope (RX1)");
    QSettings *st = wbIni();
    // the controls in a row at the top, the canvas fills the rest of the window
    auto *vbox = new QVBoxLayout(this);
    vbox->setContentsMargins(0, 0, 0, 0);
    vbox->setSpacing(0);

    auto *row = new QHBoxLayout;
    row->setContentsMargins(6, 4, 6, 4);
    row->setSpacing(6);
    row->addWidget(new QLabel("Top:"));
    topSpin = new QSpinBox;
    topSpin->setRange(-100, 20);
    topSpin->setSuffix(" dB");
    topSpin->setValue(st->value("WbScope/TopDb", -20).toInt());
    row->addWidget(topSpin);
    row->addWidget(new QLabel("Bottom:"));
    bottomSpin = new QSpinBox;
    bottomSpin->setRange(-180, -20);
    bottomSpin->setSuffix(" dB");
    bottomSpin->setValue(st->value("WbScope/BottomDb", -130).toInt());
    row->addWidget(bottomSpin);
    // both as wide as their longest value, "-160 dB": the text, the frame and the buttons only
    // (the style's own size hint adds a wide margin). The part that is not the text field is
    // measured on a trial width, so a style sheet of the program is taken into account too.
    for (QSpinBox *sb : { topSpin, bottomSpin })
    {
        sb->ensurePolished();
        QStyleOptionSpinBox opt;
        opt.initFrom(sb);
        opt.buttonSymbols = sb->buttonSymbols();
        opt.subControls = QStyle::SC_SpinBoxFrame | QStyle::SC_SpinBoxEditField | QStyle::SC_SpinBoxUp | QStyle::SC_SpinBoxDown;
        opt.frame = sb->hasFrame();
        const int trial = 200;
        opt.rect = QRect(0, 0, trial, sb->sizeHint().height());
        const QRect edit = sb->style()->subControlRect(QStyle::CC_SpinBox, &opt, QStyle::SC_SpinBoxEditField, sb);
        const int other = trial - (edit.width() > 0 ? edit.width() : trial - 24);
        const QFontMetrics fm(sb->font());
        int text = fm.horizontalAdvance("-160 dB") + 6;    // + the line edit's margins and cursor
        if (sb == bottomSpin)
            text += fm.horizontalAdvance(QLatin1Char('8'));    // v380: one character more (it was cut)
        sb->setFixedWidth(text + other);
    }
    // BPF Bypass: the receive band-pass filters bypassed while on, so the whole range comes
    // through; off whenever the window opens or closes, not stored
    bypassBox = new QCheckBox("BPF Bypass");
    bypassBox->setToolTip("Bypass the receive band-pass filters (UCP 38; off when the window closes)");
    row->addWidget(bypassBox);
    row->addStretch(1);
    // v381: the start, the end and the width of the view shown, kHz (no Hz); as wide as its widest
    // text, nothing moves
    range = new QLabel;
    range->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    range->setMinimumWidth(QFontMetrics(range->font()).horizontalAdvance(
        "Start: 88888 kHz   End: 88888 kHz   Width: 88888 kHz") + 8);
    row->addWidget(range);
    row->addSpacing(12);
    info = new QLabel;
    info->setMinimumWidth(190);
    info->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    row->addWidget(info);
    vbox->addLayout(row);

    view = new WbView;
    view->setMinimumSize(300, 200);
    view->setNyquistHz(kMicronNyquistHz);
    view->setLevels(float(topSpin->value()), float(bottomSpin->value()));
    vbox->addWidget(view, 1);

    connect(view, &WbView::hoverInfo, info, &QLabel::setText);
    connect(view, &WbView::rangeShown, this, [this](double lo, double hi) {
        const qint64 a = qRound64(lo / 1000.0), b = qRound64(hi / 1000.0);
        range->setText(QString("Start: %1 kHz   End: %2 kHz   Width: %3 kHz").arg(a).arg(b).arg(b - a));
    });
    connect(view, &WbView::tuneRequested, this, [this](double hz) {
        if (host.tune)
            host.tune(hz);
    });
    auto levelsChanged = [this] {
        view->setLevels(float(topSpin->value()), float(bottomSpin->value()));
        saveSettings();
    };
    connect(topSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, levelsChanged);
    connect(bottomSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, levelsChanged);
    connect(bypassBox, &QCheckBox::toggled, this, [this](bool on) {
        if (!trx)
            return;
        if (trx->isRemote())
        {
            // v398: the server's bypass, while its WB is ours (off with it)
            if (running && remote)
            {
                trx->remoteCommandOut(QString("micron_wb_bypass:%1;").arg(on ? 1 : 0));
                remoteSentMs = MicronTrx::monoMs();     // the frames carry the old state a while
            }
            return;
        }
        if (on)
            bypassUsed = true;
        if (on || bypassUsed)
            trx->setBpfBypass(on && isVisible());
    });
    // the view (the sweep covers what is shown) restarts the sweep with the new range and FFT size
    connect(view, &WbView::viewChanged, this, [this] {
        remoteRefused.clear();          // v398: the server's WB asked for again
        if (running)
            startSweep();
    });
    if (trx)
    {
        connect(trx, &MicronTrx::rx1Captured, this, [this] { onCaptured(); }, Qt::QueuedConnection);
        // v398: the remote mode
        connect(trx, &MicronTrx::remoteWb, this, [this](const QByteArray &f) { onRemoteFrame(f); },
                Qt::QueuedConnection);
        connect(trx, &MicronTrx::remoteWbState, this, [this](bool on, const QString &why) { onRemoteState(on, why); },
                Qt::QueuedConnection);
    }

    timer = new QTimer(this);
    timer->setInterval(50);
    connect(timer, &QTimer::timeout, this, [this] { tick(); });

    resize(1000, 620);
    const QByteArray g = st->value("WbScope/Geometry").toByteArray();
    if (!g.isEmpty())
        restoreGeometry(g);
}

WbScope::~WbScope()
{
    stopSweep();
    if (trx && bypassUsed)
        trx->setBpfBypass(false);
}

#ifdef Q_OS_WIN
// v395: the edges of the frameless window size it (6 px; the corners both ways)
bool WbScope::nativeEvent(const QByteArray &type, void *message, qintptr *result)
{
    MSG *m = static_cast<MSG *>(message);
    if (m->message == WM_NCHITTEST && windowFlags().testFlag(Qt::FramelessWindowHint)
        && !isMaximized() && !isFullScreen())
    {
        const QPoint p = mapFromGlobal(QCursor::pos());
        const int b = 6;
        const bool left = p.x() < b, right = p.x() >= width() - b;
        const bool top = p.y() < b, bottom = p.y() >= height() - b;
        LRESULT hit = 0;
        if (top && left)            hit = HTTOPLEFT;
        else if (top && right)      hit = HTTOPRIGHT;
        else if (bottom && left)    hit = HTBOTTOMLEFT;
        else if (bottom && right)   hit = HTBOTTOMRIGHT;
        else if (left)              hit = HTLEFT;
        else if (right)             hit = HTRIGHT;
        else if (top)               hit = HTTOP;
        else if (bottom)            hit = HTBOTTOM;
        if (hit)
        {
            *result = hit;
            return true;
        }
    }
    return QWidget::nativeEvent(type, message, result);
}
#endif

void WbScope::saveSettings()
{
    QSettings *st = wbIni();
    st->setValue("WbScope/TopDb", topSpin->value());
    st->setValue("WbScope/BottomDb", bottomSpin->value());
    st->sync();
}

bool WbScope::deviceReady(QString *why) const
{
    if (!trx)
    {
        *why = "No device.";
        return false;
    }
    if (trx->isRemote())
    {
        // v398: the server sweeps its RX1 (micron_wb)
        if (trx->remoteAccess() == 2)
        {
            *why = "Watching only: the WB of the server is for the one in control.";
            return false;
        }
        if (!trx->remoteRuns())
        {
            *why = "Waiting for Start: the WB window sweeps while the remote transceiver runs.";
            return false;
        }
        if (!remoteRefused.isEmpty())
        {
            *why = QString("The server: %1 (move the view to ask again).").arg(remoteRefused);
            return false;
        }
        return true;
    }
    if (trx->getModel() != MicronTrx::TRX)
    {
        *why = "SDR-Micron has no second receiver: the WB window needs the Micron-TRX.";
        return false;
    }
    if (!trx->isStreaming())
    {
        *why = "Waiting for Start: the WB window sweeps while the transceiver runs.";
        return false;
    }
    return true;
}

void WbScope::showEvent(QShowEvent *e)
{
    QWidget::showEvent(e);
    if (e->spontaneous())
        return;                         // restored from minimised: it runs already
    pushEnable(true);
    timer->start();
    emit shown(true);
}

void WbScope::hideEvent(QHideEvent *e)
{
    // spontaneous: minimised - the window is still open (RX1 stays its)
    if (e->spontaneous())
    {
        QWidget::hideEvent(e);
        return;
    }
    wbIni()->setValue("WbScope/Geometry", saveGeometry());
    timer->stop();
    pushEnable(false);
    // closing the window ends the bypass; it opens off next time
    if (bypassBox->isChecked())
    {
        const QSignalBlocker block(bypassBox);
        bypassBox->setChecked(false);
    }
    if (trx && bypassUsed && !trx->isRemote())
        trx->setBpfBypass(false);
    bypassUsed = false;
    remoteRefused.clear();
    // the picture of the range goes too: it is swept afresh when the window opens
    std::vector<float>().swap(mPow);
    std::vector<float>().swap(mDb);
    mBinHz = 0.0;
    mSegments = 0;
    view->setTrace(0, 0.0, false);
    view->clearWaterfall();
    QWidget::hideEvent(e);
    emit shown(false);
}

void WbScope::pushEnable(bool on)
{
    enabled = on;
    if (!on)
    {
        stopSweep();
        return;
    }
    tick();                             // starts the sweep when the device runs
}

void WbScope::tick()
{
    QString why;
    const bool ready = deviceReady(&why);
    if (enabled && ready && !running)
    {
        startSweep();
    }
    else if (running && (!ready || !enabled))
        stopSweep();
    // why it does not sweep: in the window title (no status line)
    const QString note = (!ready && enabled) ? why : QString();
    if (note != titleNote)
    {
        titleNote = note;
        setWindowTitle(note.isEmpty() ? QString("WB - wideband bandscope (RX1)")
                                      : QString("WB - wideband bandscope (RX1) - %1").arg(note));
    }

    // v398, the remote mode: the view (a change of the size, a drag) to the server
    if (running && remote)
        remoteView(false);

    // a part not captured in 500 ms (no RX1 packets?): taken again, the window counts it
    if (running && !remote && MicronTrx::monoMs() - armMs > kRx1TimeoutMs)
    {
        ++timeouts;
        const qint64 now = MicronTrx::monoMs();
        if (now - timeoutLogMs >= 5000)
        {
            timeoutLogMs = now;
            qWarning() << "WbScope: no RX1 capture in 500 ms at"
                       << (idx < parts.size() ? parts[idx].centerHz : 0) << "Hz";
        }
        arm();
    }

    // the receiver marker, every 250 ms
    if (++ticks >= 5)
    {
        ticks = 0;
        if (host.markerHz)
            view->setMarkerHz(host.markerHz());
        if (host.labelShift)
        {
            // a new shift: the picture already there is taken to it (no jump until it is swept)
            const float sh = host.labelShift();
            if (std::fabs(sh - lvlShift) > 0.01f)
            {
                const float d = sh - lvlShift;
                const float k = std::pow(10.0f, d / 10.0f);
                for (size_t i = 0; i < mPow.size(); ++i)
                    if (mPow[i] >= 0.0f)
                    {
                        mPow[i] *= k;
                        mDb[i] += d;
                    }
                lvlShift = sh;
                view->update();
            }
        }
        if (host.style)
        {
            WbStyle st;
            host.style(st);
            view->setStyle(st);
        }
    }
}

// MicronTransport::setMicronWbRx1(true, ...): the parts of the range shown and the FFT
void WbScope::startSweep()
{
    if (!trx)
        return;
    if (trx->isRemote())
    {
        // v398: the server sweeps, the window sends what it shows
        const bool was = running;
        running = true;
        remote = true;
        remoteView(true);
        if (!was)
        {
            remoteFrames = 0;
            qDebug().noquote() << "WbScope: the WB of the server asked for:" << remoteSent;
        }
        return;
    }
    const double vlo = view->viewLoHz(), vhi = view->viewHiHz();
    const int n = std::min(std::max((rx1FftFor(vhi - vlo) + 32) / 64 * 64, 256), 65536);
    // the parts at RX1's width, the centres on whole FFT bins
    const double span = double(MicronTrx::bs0SpanHz(kRx1Rate));
    const double binw = span / n;
    const double lo = std::min(std::max(std::min(vlo, vhi), 0.0), kMicronNyquistHz);
    const double hi = std::min(std::max(std::max(vlo, vhi), 0.0), kMicronNyquistHz);
    double step = span * (1.0 - 2.0 * kRx1CutPct / 100.0);
    step = std::max(binw, std::round(step / binw) * binw);
    if (!(hi > lo))
        return;
    std::vector<Part> p;
    for (double a = lo; a < hi && p.size() < 2000;)
    {
        const double b = std::min(a + step, hi);
        double c = std::min(std::max((a + b) / 2.0, span / 2.0), kMicronNyquistHz - span / 2.0);
        c = std::round(c / binw) * binw;
        p.push_back(Part{a, b, (qint64)std::llround(c)});
        a = b;
    }
    if (p.empty())
        return;
    if (fftN != n)
    {
        fft.init(n);
        fftN = n;
        // Blackman-Harris, 4 terms (as the band scope's FFT)
        win.resize(size_t(n));
        wsum = 0.0;
        for (int k = 0; k < n; ++k)
        {
            const double x = 2.0 * kPi * k / n;
            win[size_t(k)] = 0.35875 - 0.48829 * std::cos(x) + 0.14128 * std::cos(2 * x) - 0.01168 * std::cos(3 * x);
            wsum += win[size_t(k)];
        }
        buf.resize(size_t(n));
    }
    parts.swap(p);
    const bool was = running;
    running = true;
    trx->setWbRx1(true, kRx1Rate, kRx1UsbBytes);
    idx = 0;
    passStartMs = MicronTrx::monoMs();
    lostAtPass = trx->rx1SeqLostTotal();
    timeouts = 0;
    arm();
    if (!was)
        qDebug().noquote() << "WbScope: RX1 on," << lo / 1e6 << "-" << hi / 1e6 << "MHz," << parts.size()
                           << "parts of" << span / 1000 << "kHz, FFT" << fftN << "x" << kRx1Ffts << ", settle"
                           << kRx1Settle << "samples, USB" << kRx1UsbBytes << "bytes";
}

// MicronTransport::setMicronWbRx1(false): RX1 off, the USB size back, the resources freed
void WbScope::stopSweep()
{
    if (!running)
        return;
    running = false;
    if (remote)
    {
        // v398: the server's sweep ends (its RX1 off, its bypass off)
        remote = false;
        remoteSent.clear();
        if (trx)
            trx->remoteCommandOut("micron_wb:off;");
        if (bypassBox->isChecked())
        {
            const QSignalBlocker block(bypassBox);
            bypassBox->setChecked(false);
        }
        qDebug() << "WbScope: the WB of the server off," << remoteFrames << "frames";
        return;
    }
    if (trx)
        trx->setWbRx1(false, kRx1Rate, kRx1UsbBytes);   // the capture disarmed, its buffers freed there
    fft.release();
    fftN = 0;
    std::vector<Part>().swap(parts);
    std::vector<float>().swap(capI);
    std::vector<float>().swap(capQ);
    std::vector<double>().swap(win);
    std::vector<double>().swap(pow);
    std::vector<std::complex<double> >().swap(buf);
    qDebug() << "WbScope: RX1 off, its resources freed";
}

void WbScope::arm()
{
    if (!running || parts.empty() || !trx)
        return;
    if (idx >= parts.size())
        idx = 0;
    const qint64 c = parts[idx].centerHz;
    trx->setWbRx1Freq(c);
    trx->armRx1Capture(c, kRx1Settle, fftN * kRx1Ffts);
    armMs = MicronTrx::monoMs();
}

// MicronTransport::onRx1Captured + WidebandMonitorDialog::onMicronSegment
void WbScope::onCaptured()
{
    qint64 freq = 0;
    if (!running || !trx || !trx->takeRx1Capture(capI, capQ, &freq))
        return;
    if (idx >= parts.size() || freq != parts[idx].centerHz || fftN <= 0)
        return;
    const Part part = parts[idx];
    // the next part first: the device retunes while this one is computed
    ++idx;
    const bool sweepEnd = idx >= parts.size();
    if (sweepEnd)
        idx = 0;
    arm();

    const int n = fftN;
    const size_t have = std::min(capI.size(), capQ.size());
    const int blocks = int(have / size_t(n));
    if (blocks < 1)
        return;
    pow.assign(size_t(n), 0.0);
    for (int b = 0; b < blocks; ++b)
    {
        const size_t o = size_t(b) * size_t(n);
        for (int k = 0; k < n; ++k)
        {
            const double w = win[size_t(k)];
            buf[size_t(k)] = std::complex<double>(capI[o + size_t(k)] * w, capQ[o + size_t(k)] * w);
        }
        fft.forward(buf.data());
        // bin j of the part (0 = the lowest frequency): FFT bin j - n/2 (mod n)
        for (int j = 0; j < n; ++j)
            pow[size_t(j)] += std::norm(buf[size_t((j + n / 2) % n)]);
    }
    // dBFS per bin: a full-scale tone (|I + jQ| = 1) reads 0 dB
    const double norm = 1.0 / (double(blocks) * wsum * wsum);
    const double span = double(MicronTrx::bs0SpanHz(kRx1Rate));
    const double binw = span / n;
    const double c = double(part.centerHz);
    int j0 = int(std::ceil((part.lo - c) / binw - 1e-9)) + n / 2;
    int j1 = int(std::ceil((part.hi - c) / binw - 1e-9)) + n / 2 - 1;
    j0 = std::min(std::max(j0, 0), n - 1);
    j1 = std::min(std::max(j1, j0), n - 1);
    const double firstBinHz = c + (j0 - n / 2) * binw;
    // The scale of the Micron's own band scope (BS0 frames, the FPGA scale): its noise floor stays
    // in the same place at every width - the power per bin referred to the bin of its 48 kHz frame
    // (48000 / 4096 Hz; protocol: true dBFS = value + 3 * rate). Without it the floor moved by
    // 3 dB at every step of the FFT size (the zoom). Then the label shift of the panorama (3 * its
    // rate + the ATT / LNA compensation): the levels read as on the panorama's scale.
    const double binNorm = (48000.0 / 4096.0) / binw * std::pow(10.0, lvlShift / 10.0);

    // the picture of the range: one grid DC .. Nyquist; a new bin size (the FFT follows the zoom):
    // what is there is carried over to the new grid (the nearest old bin), not dropped
    gridFor(binw);
    const size_t total = mPow.size();
    // the window's average: exponential, in power, per bin
    const float alpha = 1.0f / float(kAverage);
    const long long idx0 = std::llround(firstBinHz / binw);
    for (int j = j0; j <= j1; ++j)
    {
        const long long k = idx0 + (j - j0);
        if (k < 0 || k >= (long long)total)
            continue;
        const float pw = float(pow[size_t(j)] * norm * binNorm + 1e-30);
        float &avg = mPow[size_t(k)];
        avg = avg < 0.0f ? pw : avg + (pw - avg) * alpha;
        mDb[size_t(k)] = 10.0f * std::log10(std::max(avg, 1e-20f));
    }
    // a waterfall row per sweep of the range shown
    view->setTrace(&mDb, binw, sweepEnd);
    if (++mSegments == 1)
        qDebug() << "WbScope: first RX1 part," << (j1 - j0 + 1) << "bins from" << firstBinHz / 1e6 << "MHz";

    if (sweepEnd)
    {
        const qint64 now = MicronTrx::monoMs();
        const quint64 lost = trx->rx1SeqLostTotal();
        const int np = int(parts.size());
        const int ms = int(now - passStartMs);
        // the pass statistics: in the log every 10 s (no status line)
        if (now - statLogMs >= 10000)
        {
            statLogMs = now;
            qDebug().noquote() << "WbScope: RX1 pass," << np << "parts in" << ms << "ms (" << (np > 0 ? ms / np : 0)
                               << "ms per part ), RX1 packets lost" << qulonglong(lost - lostAtPass)
                               << ", parts taken again" << timeouts;
        }
        passStartMs = now;
        lostAtPass = lost;
        timeouts = 0;
    }
}

// the picture of the range on the grid binw (DC .. Nyquist); a new bin size: what is there is
// carried over to the new grid (the nearest old bin), not dropped
void WbScope::gridFor(double binw)
{
    const size_t total = size_t(std::lround(kMicronNyquistHz / binw)) + 1;
    if (mPow.size() != total)
    {
        std::vector<float> np(total, -1.0f), nd(total, -200.0f);
        if (!mPow.empty() && mBinHz > 0.0)
        {
            const size_t oldN = mPow.size();
            for (size_t k = 0; k < total; ++k)
            {
                const long long o = std::llround(double(k) * binw / mBinHz);
                if (o >= 0 && o < (long long)oldN)
                {
                    np[k] = mPow[size_t(o)];
                    nd[k] = mDb[size_t(o)];
                }
            }
        }
        mPow.swap(np);
        mDb.swap(nd);
    }
    mBinHz = binw;
}

// v398: the range shown and the plot width (one point per pixel) to the server
void WbScope::remoteView(bool force)
{
    if (!trx || !running || !remote)
        return;
    const double lo = std::max(0.0, std::min(view->viewLoHz(), view->viewHiHz()));
    const double hi = std::min(kMicronNyquistHz, std::max(view->viewLoHz(), view->viewHiHz()));
    const int points = std::min(std::max(view->plotWidth(), 16), 4096);
    if (!(hi - lo >= 1000.0))
        return;
    const QString c = QString("micron_wb:on,%1,%2,%3;").arg(qRound64(lo)).arg(qRound64(hi)).arg(points);
    const qint64 now = MicronTrx::monoMs();
    if (c == remoteSent || (!force && now - remoteSentMs < 200))
        return;
    const bool first = remoteSent.isEmpty();
    remoteSent = c;
    remoteSentMs = now;
    trx->remoteCommandOut(c);
    // the server starts a new owner with the bypass off: ours again
    if (first && bypassBox->isChecked())
        trx->remoteCommandOut("micron_wb_bypass:1;");
}

// v398: a WB frame of the server: its points onto the grid (step = Hz per point), the levels on
// the panorama's scale (+ its label shift), a waterfall row when a sweep ended
void WbScope::onRemoteFrame(const QByteArray &f)
{
    if (!running || !remote)
        return;
    RemoteLink::Wb w;
    if (!RemoteLink::parseWb(f, &w))
        return;
    gridFor(w.step);
    const long long total = (long long)mPow.size();
    // point i: left + i x step .. + step; its grid bin: the one of its centre
    const double b0 = w.left / w.step + 0.5;
    for (int i = 0; i < w.points; ++i)
    {
        const int c = w.v[i];
        const long long k = (long long)std::floor(b0 + i + 0.5);
        if (c == 0 || k < 0 || k >= total)
            continue;
        mDb[size_t(k)] = float(w.floorDb + RemoteLink::Wb::value(c)) + lvlShift;
        mPow[size_t(k)] = 0.0f;         // (>= 0: data; the label shift moves it)
    }
    view->setTrace(&mDb, w.step, w.rows > 0);
    if (++remoteFrames == 1)
        qDebug().noquote() << "WbScope: the first WB frame of the server," << w.points << "points from"
                           << w.left / 1e6 << "MHz, FFT" << w.fft << "," << w.parts << "parts";
    // the bypass as the server has it (it may have ended it)
    if (bypassBox->isChecked() != w.bypass && MicronTrx::monoMs() - remoteSentMs > 1000)
    {
        const QSignalBlocker block(bypassBox);
        bypassBox->setChecked(w.bypass);
    }
    const qint64 now = MicronTrx::monoMs();
    if (now - statLogMs >= 10000)
    {
        statLogMs = now;
        qDebug().noquote() << "WbScope: the WB of the server," << w.parts << "parts in" << w.passMs << "ms, FFT"
                           << w.fft << "," << remoteFrames << "frames";
    }
}

// v398: micron_wb:on (ours) / micron_wb:off,<why> or an error of micron_wb (not ours)
void WbScope::onRemoteState(bool on, const QString &why)
{
    if (on || !running || !remote || why == "closed")
        return;
    remoteRefused = why.isEmpty() ? QString("the WB is off") : why;
    qWarning().noquote() << "WbScope: the WB of the server:" << remoteRefused;
    tick();                             // stops (the title says why)
}
