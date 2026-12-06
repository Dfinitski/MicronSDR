/*
 * StatusBar - see StatusBar.h
 */
#include "StatusBar.h"
#include "Theme.h"

#include <QLabel>
#include <QHBoxLayout>
#include <QDateTime>
#include <QElapsedTimer>
#include <QPainter>
#include <QPixmap>
#include <QFontMetrics>
#include <QThread>
#include <QLocale>
#include <QPolygonF>
#include <QPainterPath>
#include <QImage>
#include <QFontMetrics>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

static QElapsedTimer &wallClock()
{
    static QElapsedTimer t;
    if(!t.isValid())
        t.start();
    return t;
}

// a small processor chip icon (green), drawn - no image file needed
static QPixmap chipIcon()
{
    QPixmap pm(14, 14);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    QColor c(0x5C, 0xC0, 0x5C);
    p.setPen(c);
    p.drawRect(3, 3, 7, 7);
    p.fillRect(5, 5, 4, 4, c);
    for(int i = 4; i <= 9; i += 2)
    {
        p.drawLine(i, 0, i, 2);
        p.drawLine(i, 11, i, 13);
        p.drawLine(0, i, 2, i);
        p.drawLine(11, i, 13, i);
    }
    return pm;
}

// ---- the network meter of the remote mode -----------------------------------------------------
// two connected computers (the round trip), white on the dark bar: drawn on a 512 grid, made at
// 4x and scaled down smoothly (no image file needed)
static QPixmap pingIcon(int size)
{
    const int big = size * 4;
    QImage im(big, big, QImage::Format_ARGB32_Premultiplied);
    im.fill(Qt::transparent);
    QPainter p(&im);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.scale(big / 512.0, big / 512.0);
    p.setPen(Qt::NoPen);
    p.setBrush(Qt::white);
    auto monitor = [&p](double dx, double dy) {
        QPainterPath m;
        m.addRoundedRect(QRectF(265 + dx, 5 + dy, 242, 185), 30, 30);
        QPainterPath hole;
        hole.addRect(QRectF(290 + dx, 30 + dy, 192, 110));
        hole.addEllipse(QPointF(387 + dx, 163 + dy), 11, 11);
        p.drawPath(m.subtracted(hole));
        QPolygonF stand;                // the foot under the screen
        stand << QPointF(368 + dx, 188 + dy) << QPointF(406 + dx, 188 + dy) << QPointF(430 + dx, 222 + dy)
              << QPointF(430 + dx, 236 + dy) << QPointF(344 + dx, 236 + dy) << QPointF(344 + dx, 222 + dy);
        p.drawPolygon(stand);
    };
    monitor(0, 0);                      // up right
    monitor(-260, 272);                 // down left
    // the links: an L at the upper left, an L at the lower right
    p.drawRect(QRectF(113, 82, 25, 168));
    p.drawRect(QRectF(113, 82, 120, 25));
    p.drawRect(QRectF(375, 262, 25, 121));
    p.drawRect(QRectF(278, 358, 122, 25));
    p.end();
    return QPixmap::fromImage(im.scaled(size, size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
}

// [green down arrow] RX rate  [orange up arrow] TX rate  [two computers] round trip
class NetMeter : public QWidget
{
public:
    explicit NetMeter(QWidget *parent) : QWidget(parent)
    {
        // drawn on the bar itself: no background of its own (the window style paints the widgets)
        setAttribute(Qt::WA_NoSystemBackground, true);
        setAttribute(Qt::WA_TranslucentBackground, true);
        setAutoFillBackground(false);
        setStyleSheet("background: transparent; border: none;");
        QFont f("Tahoma");
        f.setPointSize(8);
        setFont(f);
        icon = pingIcon(14);
        fit();
        hide();
    }
    void push(int rxBps, int txBps, int rtt)
    {
        rx = rxBps * 8 / 1000.0;
        tx = txBps * 8 / 1000.0;
        rttMs = rtt;
        setToolTip(QString("Remote: received %1, sent %2%3").arg(rate(rx), rate(tx))
                       .arg(rtt >= 0 ? QString(", round trip %1 ms").arg(rtt) : QString()));
        fit();
        update();
    }
    void clear()
    {
        rx = tx = 0;
        rttMs = -1;
        wRx = wTx = wRtt = 0;
        fit();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        const QColor green(0x5C, 0xC0, 0x5C), orange(0xE0, 0x7A, 0x1F), text(Theme::qcolor("color.statusbar.text"));
        const int h = height();
        auto arrow = [&](int x, bool down, const QColor &c) {
            QPolygonF t;
            if(down)
                t << QPointF(x, 6) << QPointF(x + 8, 6) << QPointF(x + 4, 12);
            else
                t << QPointF(x, 12) << QPointF(x + 8, 12) << QPointF(x + 4, 6);
            p.setPen(Qt::NoPen);
            p.setBrush(c);
            p.drawPolygon(t);
        };
        int x = 0;
        arrow(x, true, green);
        p.setPen(text);
        p.drawText(QRect(x + ARROW, 0, wRx, h), Qt::AlignVCenter | Qt::AlignLeft, rate(rx));
        x += ARROW + wRx + GAP;
        arrow(x, false, orange);
        p.setPen(text);
        p.drawText(QRect(x + ARROW, 0, wTx, h), Qt::AlignVCenter | Qt::AlignLeft, rate(tx));
        x += ARROW + wTx + GAP;
        p.drawPixmap(x, (h - icon.height()) / 2, icon);
        x += icon.width() + 4;
        p.setPen(text);
        p.drawText(QRect(x, 0, width() - x, h), Qt::AlignVCenter | Qt::AlignLeft,
                   rttText());
    }

private:
    static QString rate(double kbps)
    {
        if(kbps >= 1000.0)
            return QString::number(kbps / 1000.0, 'f', kbps >= 10000.0 ? 0 : 2) + " Mb/s";
        return QString::number(kbps, 'f', kbps < 10.0 ? 1 : 0) + " kb/s";
    }
    QString rttText() const { return rttMs >= 0 ? QString("%1 ms").arg(rttMs) : QString("-- ms"); }
    // the width as the texts need it (no empty room at the end: the gap to the next element of
    // the bar is the one of the layout); a text slot only grows (the bar does not jump each second)
    void fit()
    {
        const QFontMetrics fm(font());
        wRx = qMax(wRx, fm.horizontalAdvance(rate(rx)));
        wTx = qMax(wTx, fm.horizontalAdvance(rate(tx)));
        wRtt = qMax(wRtt, fm.horizontalAdvance(rttText()));
        const int w = 2 * ARROW + wRx + wTx + 2 * GAP + icon.width() + 4 + wRtt + 1;
        if(w != width())
            setFixedSize(w, 18);
    }
    enum { ARROW = 11, GAP = 8 };       // the arrow with its gap to the text; between the groups
    QPixmap icon;
    int wRx = 0, wTx = 0, wRtt = 0;     // the text slots
    double rx = 0, tx = 0;
    int rttMs = -1;
};

MicronStatusBar::MicronStatusBar(QWidget *parent) : QWidget(parent)
{
    setObjectName("MicronStatusBar");
    setAttribute(Qt::WA_StyledBackground, true);
    setFixedHeight(22);
    // the colours of the theme (Theme.h; Deep Ocean: the bar #00212a, its top line #0f4c5c, the
    // texts #93a1a1 - was #2B2B2B / #3C3C3C / #D0D0D0)
    setStyleSheet(Theme::resolve("#MicronStatusBar { background-color: {{color.statusbar.background}};"
                                 " border-top: 1px solid {{color.statusbar.line}}; }"
                                 "QLabel { color: {{color.statusbar.text}}; background: transparent; }"));
    QFont f("Tahoma");
    f.setPointSize(8);
    lbSize = new QLabel(this);
    lbCpuIcon = new QLabel(this);
    lbCpu = new QLabel(this);
    lbUtc = new QLabel(this);
    lbLocal = new QLabel(this);
    for(QLabel *l : { lbSize, lbCpu, lbUtc, lbLocal })
        l->setFont(f);
    lbCpuIcon->setPixmap(chipIcon());
    lbCpuIcon->setToolTip(tr("CPU load of the program"));
    lbCpu->setToolTip(tr("CPU load of the program"));
    lbSize->setToolTip(tr("Window size"));
    nTools = 0;
    hl = new QHBoxLayout(this);
    hl->setContentsMargins(6, 0, 8, 0);
    // v334: the gaps set one by one (the spacing of the layout 0): 5 px after the CPU load to the
    // next item (the network meter or the first tool button), the others as before
    hl->setSpacing(0);
    hl->addWidget(lbSize);
    hl->addSpacing(18);
    hl->addWidget(lbCpuIcon);
    hl->addSpacing(6);
    hl->addWidget(lbCpu);
    // the CPU load in a field as wide as "100%", the number on the left: the items after it stay
    // in place when the number changes
    lbCpu->setFixedWidth(QFontMetrics(f).horizontalAdvance("100%"));
    hl->addSpacing(5);
    net = new NetMeter(this);
    hl->addWidget(net, 0, Qt::AlignVCenter);
    hl->addSpacing(0);                  // after the network meter: 14 px while it is shown (setNet)
    hl->addSpacing(6);
    hl->addStretch(1);
    hl->addSpacing(6);
    hl->addWidget(lbUtc);
    hl->addSpacing(6);
    hl->addStretch(1);
    hl->addSpacing(6);
    hl->addWidget(lbLocal);
    cpuCount = qMax(1, QThread::idealThreadCount());
    lastWallMs = wallClock().elapsed();
    lastCpu100ns = processCpu100ns();
    lastClockSec = -1;
    lbCpu->setText("0%");
    tick();
}

void MicronStatusBar::addTool(QWidget *w)
{
    // after the network meter and its gap; 6 px between the buttons (v334)
    int at = hl->indexOf(net) + 2 + (nTools ? 2*nTools - 1 : 0);
    if(nTools)
        hl->insertSpacing(at++, 6);
    hl->insertWidget(at, w, 0, Qt::AlignVCenter);
    nTools++;
}

// the gap after the network meter (v334): 14 px while it is shown, none while hidden
void MicronStatusBar::netGap(int px)
{
    if(QSpacerItem *g = hl->itemAt(hl->indexOf(net) + 1)->spacerItem())
    {
        if(g->sizeHint().width() != px)
        {
            g->changeSize(px, 0, QSizePolicy::Fixed, QSizePolicy::Minimum);
            hl->invalidate();
        }
    }
}

void MicronStatusBar::setNet(bool on, int rxBytesPerSec, int txBytesPerSec, int rttMs)
{
    if(!on)
    {
        net->clear();
        net->hide();
        netGap(0);
        return;
    }
    net->push(rxBytesPerSec, txBytesPerSec, rttMs);
    net->show();
    netGap(14);
}

void MicronStatusBar::setWindowSize(int w, int h)
{
    lbSize->setText(QString("%1x%2").arg(w).arg(h));
}

qint64 MicronStatusBar::processCpu100ns()
{
#ifdef Q_OS_WIN
    FILETIME c, e, k, u;
    if(GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u))
    {
        ULARGE_INTEGER a, b;
        a.LowPart = k.dwLowDateTime; a.HighPart = k.dwHighDateTime;
        b.LowPart = u.dwLowDateTime; b.HighPart = u.dwHighDateTime;
        return (qint64)(a.QuadPart + b.QuadPart);
    }
#endif
    return -1;
}

void MicronStatusBar::tick()
{
    // may be called often (the program's 21 ms timer): the clocks when the second changes, the
    // CPU load at most once a second
    QDateTime now = QDateTime::currentDateTime();
    qint64 sec = now.toSecsSinceEpoch();
    if(sec != lastClockSec)
    {
        lastClockSec = sec;
        QLocale en(QLocale::English);
        lbUtc->setText(now.toUTC().toString("hh:mm:ss") + " UTC");
        lbLocal->setText(en.toString(now.date(), "ddd d MMMM yyyy") + "      " + now.toString("hh:mm:ss") + " LOC");
    }
    // CPU load of the program since the last measurement, in % of the whole processor (all cores)
    qint64 wall = wallClock().elapsed();
    if(wall - lastWallMs < 1000)
        return;
    qint64 cpu = processCpu100ns();
    if(cpu >= 0 && lastCpu100ns >= 0 && wall > lastWallMs)
    {
        double used = (cpu - lastCpu100ns) / 10000.0;       // ms
        double pct = 100.0 * used / (double)(wall - lastWallMs) / cpuCount;
        lbCpu->setText(QString::number(qBound(0, qRound(pct), 100)) + "%");
    }
    lastWallMs = wall;
    lastCpu100ns = cpu;
}
