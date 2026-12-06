// The PureSignal window: see PsWindow.h
#include "PsWindow.h"
#include "PsUnit.h"
#include "TxChain.h"
#include <QPainter>
#include <QPushButton>
#include <QRadioButton>
#include <QButtonGroup>
#include <QCheckBox>
#include <QSpinBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QTimer>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QGridLayout>
#include <QDir>
#include <QRegularExpression>
#include <QFile>
#include <QFileInfo>
#include <QDateTime>
#include <cmath>
#include <complex>
#include <vector>
#include <algorithm>

static const char *STYLE =
    "QWidget { background: #2b2b2b; color: #e0e0e0; }"
    "QGroupBox { border: 1px solid #555555; margin-top: 8px; }"
    "QGroupBox::title { subcontrol-origin: margin; left: 6px; padding: 0 3px; }"
    "QPushButton { background: #3a3a3a; border: 1px solid #707070; padding: 2px 8px; }"
    "QPushButton:checked { background: #2f6f2f; border-color: #a0e0a0; }"
    "QPushButton:disabled { color: #707070; }"
    "QSpinBox, QDoubleSpinBox { background: #1e1e1e; border: 1px solid #555555; }";

// ---- PsPlot ----------------------------------------------------------------------------------

PsPlot::PsPlot(QWidget *parent)
    : QWidget(parent)
{
    setMinimumSize(300, 230);
}

void PsPlot::setAxes(const QString &t, const QString &xName, const QString &yName,
                     double x0, double x1, double y0, double y1, double xStep, double yStep)
{
    title = t;
    xn = xName;
    yn = yName;
    xa = x0; xb = x1; ya = y0; yb = y1; xs = xStep; ys = yStep;
    update();
}

void PsPlot::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), QColor("#141414"));
    const QFontMetrics fm(font());
    const int l = fm.horizontalAdvance("-100.0") + 8, r = 10, t = fm.height() + 6, b = 2 * fm.height() + 6;
    const QRect a(l, t, width() - l - r, height() - t - b);
    if(a.width() < 20 || a.height() < 20)
        return;
    auto X = [&](double v) { return a.left() + (v - xa) / (xb - xa) * a.width(); };
    auto Y = [&](double v) { return a.bottom() - (v - ya) / (yb - ya) * a.height(); };
    // grid and labels
    p.setPen(QColor("#e0e0e0"));
    p.drawText(QRect(0, 0, width(), t), Qt::AlignCenter, title);
    QPen grid(QColor("#353535"));
    for(double v = std::ceil(xa / xs) * xs; v <= xb + 1e-9; v += xs)
    {
        p.setPen(grid);
        p.drawLine(QPointF(X(v), a.top()), QPointF(X(v), a.bottom()));
        p.setPen(QColor("#a0a0a0"));
        const QString s = QString::number(v, 'g', 4);
        p.drawText(QRectF(X(v) - 30, a.bottom() + 2, 60, fm.height()), Qt::AlignHCenter | Qt::AlignTop, s);
    }
    for(double v = std::ceil(ya / ys) * ys; v <= yb + 1e-9; v += ys)
    {
        p.setPen(grid);
        p.drawLine(QPointF(a.left(), Y(v)), QPointF(a.right(), Y(v)));
        p.setPen(QColor("#a0a0a0"));
        p.drawText(QRectF(0, Y(v) - fm.height() / 2.0, l - 4, fm.height()), Qt::AlignRight | Qt::AlignVCenter,
                   QString::number(v, 'g', 4));
    }
    p.setPen(QColor("#707070"));
    p.drawRect(a);
    p.setPen(QColor("#a0a0a0"));
    p.drawText(QRect(a.left(), height() - fm.height() - 2, a.width(), fm.height()), Qt::AlignHCenter, xn);
    p.save();
    p.translate(fm.height() / 2 + 1, a.center().y());
    p.rotate(-90);
    p.restore();
    p.drawText(QRect(a.left() + 4, a.top() + 2, a.width() - 8, fm.height()), Qt::AlignLeft, yn);
    // the series (clipped to the plot)
    p.setClipRect(a);
    p.setRenderHint(QPainter::Antialiasing, true);
    int ly = a.top() + 2 + fm.height();
    for(const Series &s : ser)
    {
        if(s.dots)
        {
            p.setPen(Qt::NoPen);
            p.setBrush(s.col);
            for(const QPointF &q : s.pts)
                p.drawEllipse(QPointF(X(q.x()), Y(q.y())), 1.3, 1.3);
        }
        else if(s.pts.size() > 1)
        {
            QPolygonF poly;
            poly.reserve(s.pts.size());
            for(const QPointF &q : s.pts)
                poly << QPointF(X(q.x()), Y(q.y()));
            p.setPen(QPen(s.col, 1.6));
            p.setBrush(Qt::NoBrush);
            p.drawPolyline(poly);
        }
        if(!s.name.isEmpty())
        {
            p.setPen(s.col);
            p.drawText(QRect(a.left() + 4, ly, a.width() - 8, fm.height()), Qt::AlignRight, s.name);
            ly += fm.height();
        }
    }
    if(!note.isEmpty())
    {
        p.setPen(QColor("#e0c060"));
        p.drawText(a.adjusted(8, 8, -8, -8), Qt::AlignCenter | Qt::TextWordWrap, note);
    }
}

// ---- PsWindow --------------------------------------------------------------------------------

QString PsWindow::corrFile(const QString &band)
{
    QDir().mkpath(QDir::homePath() + "/MicronSDR/PureSignal");
    QString b = band;
    b.replace(QRegularExpression("[^A-Za-z0-9_.-]"), "_");
    return QDir::homePath() + "/MicronSDR/PureSignal/" + b + ".ps";
}

PsWindow::PsWindow(PsUnit *p, const Host &host, QWidget *parent)
    : QWidget(parent), ps(p), h(host)
{
    setWindowTitle("MicronSDR PureSignal");
    setStyleSheet(STYLE);
    QVBoxLayout *vb = new QVBoxLayout(this);
    vb->setContentsMargins(6, 6, 6, 6);
    vb->setSpacing(6);

    // ---- the controls ----
    QHBoxLayout *r1 = new QHBoxLayout;
    pbOn = new QPushButton("PS", this);
    pbOn->setCheckable(true);
    pbOn->setToolTip("PureSignal on / off (the PS button of the main window)");
    pb2Tone = new QPushButton("2 TONE", this);
    pb2Tone->setCheckable(true);
    pb2Tone->setToolTip("Transmit the two-tone test signal (USB, the Drive of the band). The signal for\n"
                        "the calibration and for finding the delay; its peak should be near 0 dBFS");
    rbAuto = new QRadioButton("Auto", this);
    rbAuto->setToolTip("Calculating again and again while transmitting: the correction follows the PA\n"
                       "(frequency, Drive, temperature)");
    rbSingle = new QRadioButton("Single", this);
    rbSingle->setToolTip("One calculation at the next transmission, then the correction is kept as it is");
    QButtonGroup *bg = new QButtonGroup(this);
    bg->addButton(rbAuto);
    bg->addButton(rbSingle);
    pbCal = new QPushButton("Calibrate", this);
    pbCal->setToolTip("Drop the correction and calculate it once again (Single) at the next / this transmission");
    pbReset = new QPushButton("Reset", this);
    pbReset->setToolTip("Drop the correction (the PA uncorrected until the next calculation)");
    pbSave = new QPushButton("Save", this);
    pbSave->setToolTip("Save the correction of the band transmitted on to a file");
    pbLoad = new QPushButton("Load", this);
    pbLoad->setToolTip("Load the saved correction of the band: applied at once and kept (fixed);\n"
                       "Auto / Calibrate / Reset start calculating again");
    chbAutoLoad = new QCheckBox("load on a band change", this);
    chbAutoLoad->setToolTip("A band change: the saved correction of the new band is loaded (if there is one)");
    r1->addWidget(pbOn);
    r1->addWidget(pb2Tone);
    r1->addSpacing(12);
    r1->addWidget(rbAuto);
    r1->addWidget(rbSingle);
    r1->addWidget(pbCal);
    r1->addWidget(pbReset);
    r1->addSpacing(12);
    r1->addWidget(pbSave);
    r1->addWidget(pbLoad);
    r1->addWidget(chbAutoLoad);
    r1->addStretch(1);
    vb->addLayout(r1);

    QHBoxLayout *r2 = new QHBoxLayout;
    chbAttAuto = new QCheckBox("Attenuator automatic", this);
    chbAttAuto->setToolTip("While transmitting with PS the attenuator of the receiver (UCP 34) holds the\n"
                           "feedback peak at -20 .. -10 dBFS");
    sbAtt = new QSpinBox(this);
    sbAtt->setRange(0, 31);
    sbAtt->setSuffix(" dB");
    sbAtt->setToolTip("The attenuator while transmitting (fixed when 'automatic' is off)");
    QLabel *lD = new QLabel("Delay D:", this);
    sbD = new QDoubleSpinBox(this);
    sbD->setRange(27.0, 33.0);
    sbD->setDecimals(2);
    sbD->setSingleStep(0.01);
    sbD->setSuffix(" samples");
    sbD->setToolTip("tau = N(SN, k) + 8 * phase / 1600 + j - D: the delay of the loop TX -> RX in TX samples\n"
                    "(30.08 digital + the hardware). Typed: used at once (as searched)");
    pbSearch = new QPushButton("Search", this);
    pbSearch->setToolTip("Find D (and the IQ convention) again at the next transmission: 2 TONE or speech\n"
                         "(a single tone cannot show a delay)");
    r2->addWidget(chbAttAuto);
    r2->addWidget(sbAtt);
    r2->addSpacing(16);
    r2->addWidget(lD);
    r2->addWidget(sbD);
    r2->addWidget(pbSearch);
    r2->addStretch(1);
    vb->addLayout(r2);

    // ---- the state ----
    QGroupBox *gs = new QGroupBox("State", this);
    QVBoxLayout *gv = new QVBoxLayout(gs);
    gv->setContentsMargins(6, 10, 6, 4);
    gv->setSpacing(2);
    lbState = new QLabel(gs);
    lbLevels = new QLabel(gs);
    lbDelay = new QLabel(gs);
    lbInfo = new QLabel(gs);
    lbFile = new QLabel(gs);
    for(QLabel *l : { lbState, lbLevels, lbDelay, lbInfo, lbFile })
    {
        l->setTextFormat(Qt::RichText);
        l->setTextInteractionFlags(Qt::TextSelectableByMouse);
        gv->addWidget(l);
    }
    lbInfo->setToolTip("WDSP calcc info[0..15] as it is: 0..7 the result flags of the last calculation\n"
                       "(4: the feedback level 256 x hw_scale / rx_scale), 14: the correction runs,\n"
                       "15: the state (0 RESET 1 WAIT 2 MOXDELAY 3 SETUP 4 COLLECT 5 MOXCHECK 6 CALC\n"
                       "7 DELAY 8 STAYON 9 TURNON)");
    vb->addWidget(gs);

    // ---- the plots ----
    QHBoxLayout *r3 = new QHBoxLayout;
    plAm = new PsPlot(this);
    plAm->setAxes("AM/AM (the last calculation)", "input amplitude (1 = HW peak)", "output",
                  0.0, 1.1, 0.0, 1.1, 0.1, 0.1);
    plPm = new PsPlot(this);
    plPm->setAxes("AM/PM (the last calculation)", "input amplitude (1 = HW peak)", "phase, deg",
                  0.0, 1.1, -10.0, 10.0, 0.1, 2.0);
    r3->addWidget(plAm, 1);
    r3->addWidget(plPm, 1);
    vb->addLayout(r3, 1);
    plSpec = new PsPlot(this);
    plSpec->setAxes("Spectrum: feedback (yellow) and sent (grey), each to its peak", "kHz from the TX frequency",
                    "dB", -12.0, 12.0, -100.0, 0.0, 2.0, 10.0);
    vb->addWidget(plSpec, 1);
    resize(980, 820);

    // ---- the actions ----
    connect(pbOn, &QPushButton::clicked, this, [this](bool on) { if(h.setPsOn) h.setPsOn(on); refresh(); });
    connect(pb2Tone, &QPushButton::clicked, this, [this](bool on) { if(h.setTwoTone) h.setTwoTone(on); refresh(); });
    connect(rbAuto, &QRadioButton::toggled, this, [this](bool on) { if(on && !updating) ps->setMode(PsUnit::MODE_AUTO); });
    connect(rbSingle, &QRadioButton::toggled, this, [this](bool on) { if(on && !updating) ps->setMode(PsUnit::MODE_SINGLE); });
    connect(pbCal, &QPushButton::clicked, this, [this]() {
        ps->setMode(PsUnit::MODE_SINGLE);
        ps->resetCorrection();
        refresh();
    });
    connect(pbReset, &QPushButton::clicked, this, [this]() { ps->resetCorrection(); });
    connect(pbSave, &QPushButton::clicked, this, [this]() {
        if(h.bandName)
            ps->saveCorrection(corrFile(h.bandName()));
        QTimer::singleShot(500, this, &PsWindow::refresh);
    });
    connect(pbLoad, &QPushButton::clicked, this, [this]() {
        if(h.bandName)
            ps->restoreCorrection(corrFile(h.bandName()));
    });
    connect(chbAutoLoad, &QCheckBox::toggled, this, [this](bool on) { if(!updating && h.setAutoLoad) h.setAutoLoad(on); });
    connect(chbAttAuto, &QCheckBox::toggled, this, [this](bool on) {
        if(!updating && h.setAtt)
            h.setAtt(on, sbAtt->value());
        sbAtt->setEnabled(!on);
    });
    connect(sbAtt, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int v) {
        if(!updating && h.setAtt)
            h.setAtt(chbAttAuto->isChecked(), v);
    });
    connect(sbD, &QDoubleSpinBox::editingFinished, this, [this]() {
        if(std::fabs(sbD->value() - ps->delay()) > 0.004)
            ps->setDelay(sbD->value(), true, ps->conj());
    });
    connect(pbSearch, &QPushButton::clicked, this, [this]() { ps->searchDelay(); });

    timer = new QTimer(this);
    timer->setInterval(300);
    connect(timer, &QTimer::timeout, this, &PsWindow::refresh);
    refresh();
}

void PsWindow::showEvent(QShowEvent *)
{
    refresh();
    timer->start();
}

void PsWindow::hideEvent(QHideEvent *)
{
    timer->stop();
}

void PsWindow::refresh()
{
    updateControls();
    updateCurves();
    updateSpectrum();
}

static QString dbs(double v, int prec = 1)
{
    return v <= -150.0 ? QString("--") : QString::number(v, 'f', prec);
}

void PsWindow::updateControls()
{
    updating = true;
    const bool on = h.psOn ? h.psOn() : false;
    pbOn->setChecked(on);
    pb2Tone->setChecked(h.twoToneOn ? h.twoToneOn() : false);
    rbAuto->setChecked(ps->mode() == PsUnit::MODE_AUTO);
    rbSingle->setChecked(ps->mode() == PsUnit::MODE_SINGLE);
    chbAutoLoad->setChecked(h.autoLoad ? h.autoLoad() : false);
    const bool aa = h.attAuto ? h.attAuto() : true;
    chbAttAuto->setChecked(aa);
    sbAtt->setEnabled(!aa);
    if(!sbAtt->hasFocus() && h.attDb)
        sbAtt->setValue(h.attDb());
    if(!sbD->hasFocus())
        sbD->setValue(ps->delay());
    updating = false;

    const PsUnit::Status s = ps->status();
    static const char *stName[] = { "off", "on, not transmitting", "NO FEEDBACK", "finding the delay / IQ",
                                    "collecting", "correcting", "no PureSignal in libwdsp.dll", "CW: not possible" };
    static const char *wdName[] = { "RESET", "WAIT", "MOXDELAY", "SETUP", "COLLECT", "MOXCHECK", "CALC",
                                    "DELAY", "STAYON", "TURNON" };
    const char *col = s.state == PsUnit::ST_CORRECTING || (s.state == PsUnit::ST_IDLE && s.correcting) ? "#60d060"
                    : (s.state == PsUnit::ST_NOFEEDBACK || s.state == PsUnit::ST_NOLIB) ? "#ff6060" : "#e0c060";
    lbState->setText(QString("<b>PS:</b> <span style='color:%1'>%2</span> &nbsp; <b>WDSP calcc:</b> %3 (%4) &nbsp; "
                             "<b>correction:</b> %5 &nbsp; <b>mode:</b> %6")
                     .arg(on ? col : "#a0a0a0").arg(stName[qBound(0, s.state, 7)])
                     .arg(wdName[qBound(0, s.wdspState, 9)]).arg(s.wdspState)
                     .arg(s.correcting ? "<span style='color:#60d060'>applied</span>" : "none")
                     .arg(ps->mode() == PsUnit::MODE_AUTO ? "Auto" : "Single"));
    const double txpk = ps->txPeak() > 0.0 ? 20.0 * std::log10(ps->txPeak()) : -200.0;
    const bool tx = h.transmitting ? h.transmitting() : false;
    lbLevels->setText(QString("<b>Feedback peak:</b> %1 dBFS (target -20 .. -10) &nbsp; <b>WDSP level:</b> %2 "
                              "&nbsp; <b>TX peak:</b> <span style='color:%3'>%4 dBFS</span> (needs about 0) &nbsp; "
                              "<b>packets/s:</b> used %5, skipped %6, CLIP %7 &nbsp; <b>attenuator:</b> %8 dB")
                      .arg(tx ? dbs(s.peakDb) : QString("--")).arg(s.fbLevel)
                      .arg(txpk > -1.5 || txpk < -150 ? "#e0e0e0" : "#ff9040").arg(dbs(txpk))
                      .arg(s.used * 4).arg(s.skipped * 4).arg(s.clip * 4).arg(s.att));
    lbDelay->setText(QString("<b>Delay D:</b> %1 TX samples = %2 us (%3) &nbsp; <b>feedback IQ:</b> %4 &nbsp; "
                             "<b>HW peak:</b> %5")
                     .arg(ps->delay(), 0, 'f', 2).arg(ps->delay() / 0.048, 0, 'f', 1)
                     .arg(ps->delaySearched() ? QString("searched, residual %1 dB").arg(s.residualDb, 0, 'f', 1)
                                              : QString("not searched yet"))
                     .arg(ps->conj() < 0 ? QString("not known yet") : ps->conj() ? QString("conjugated") : QString("as sent"))
                     .arg(ps->hwPeak(), 0, 'f', 2));
    int info[16];
    ps->wdspInfo(info);
    QString is;
    for(int i = 0; i < 16; i++)
        is += QString::number(info[i]) + (i == 15 ? "" : " ");
    lbInfo->setText("<b>calcc info[0..15]:</b> " + is);
    const QString f = h.bandName ? corrFile(h.bandName()) : QString();
    const QFileInfo fi(f);
    lbFile->setText(QString("<b>Saved correction of this band:</b> %1 %2")
                    .arg(f.toHtmlEscaped())
                    .arg(fi.exists() ? "(" + fi.lastModified().toString("yyyy-MM-dd hh:mm") + ")" : QString("(none)")));
}

// AM/AM and AM/PM from the last calculation of calcc
void PsWindow::updateCurves()
{
    TxChain *t = ps->chain();
    static std::vector<double> x(TxChain::PS_DISP_MAX), ym(TxChain::PS_DISP_MAX), yc(TxChain::PS_DISP_MAX),
        ys(TxChain::PS_DISP_MAX), xm(TxChain::PS_DISP_PTS), mc(TxChain::PS_DISP_PTS), xa(TxChain::PS_DISP_PTS),
        ac(TxChain::PS_DISP_PTS);
    int n = 0, c = 0;
    if(!t || !t->psDisp(x.data(), ym.data(), yc.data(), ys.data(), xm.data(), mc.data(), xa.data(), ac.data(), n, c))
    {
        const QString why = t ? "no calculation yet: transmit 2 TONE (or speech) with PS on" : "no PureSignal in the library";
        plAm->setSeries({});
        plPm->setSeries({});
        plAm->setNote(why);
        plPm->setNote(why);
        return;
    }
    c = std::min(c, (int)TxChain::PS_DISP_PTS);
    // the measured pairs: input = |tx| / HW peak, output = |rx| normalized (1 at the input 1),
    // phase of rx against tx; binned for the prediction
    const int NB = 64;
    const double BMAX = 1.25;
    std::vector<double> bo(NB, 0.0), bc(NB, 0.0), bs(NB, 0.0);
    std::vector<int> bn(NB, 0);
    QVector<QPointF> am, pm;
    am.reserve(n / 2 + 1);
    pm.reserve(n / 2 + 1);
    // the phase of small signals (input below 0.25) = 0
    double c0 = 0, s0 = 0;
    for(int i = 0; i < n; i++)
    {
        const double in = x[i] * ym[i];
        if(in < 0.25)
        {
            c0 += yc[i];
            s0 += -ys[i];
        }
    }
    const double ph0 = (c0 != 0.0 || s0 != 0.0) ? std::atan2(s0, c0) : 0.0;
    double ymax = 1.1;
    for(int i = 0; i < n; i++)
    {
        const double in = x[i] * ym[i], out = x[i];
        double ph = std::atan2(-ys[i], yc[i]) - ph0;
        while(ph > M_PI) ph -= 2 * M_PI;
        while(ph < -M_PI) ph += 2 * M_PI;
        if(i % 2 == 0)
        {
            am << QPointF(in, out);
            pm << QPointF(in, ph * 180.0 / M_PI);
        }
        const int b = (int)(in / BMAX * NB);
        if(b >= 0 && b < NB)
        {
            bo[b] += out;
            bc[b] += std::cos(ph);
            bs[b] += std::sin(ph);
            bn[b]++;
        }
        ymax = std::max(ymax, out);
    }
    // the PA as measured: output / phase at an input (linear between the bin centres with data)
    auto pa = [&](double v, double &o, double &p) {
        int lo = -1, hi = -1;
        double vlo = 0, vhi = 0;
        for(int b = 0; b < NB; b++)
        {
            if(!bn[b])
                continue;
            const double ctr = (b + 0.5) * BMAX / NB;
            if(ctr <= v) { lo = b; vlo = ctr; }
            if(ctr >= v && hi < 0) { hi = b; vhi = ctr; }
        }
        if(lo < 0 && hi < 0)
            return false;
        if(lo < 0) { lo = hi; vlo = vhi; }
        if(hi < 0) { hi = lo; vhi = vlo; }
        const double f = (vhi > vlo) ? (v - vlo) / (vhi - vlo) : 0.0;
        const double o1 = bo[lo] / bn[lo], o2 = bo[hi] / bn[hi];
        const double p1 = std::atan2(bs[lo], bc[lo]), p2 = std::atan2(bs[hi], bc[hi]);
        o = o1 + f * (o2 - o1);
        p = p1 + f * (p2 - p1);
        return true;
    };
    // the predistortion (iqc): the amplitude sent for the one wanted, its phase; the prediction
    double a0 = 0.0;
    for(int k = 0; k < c; k++)
        if(xa[k] >= 0.1)
        {
            a0 = ac[k];                 // the correction phase of small signals = 0
            break;
        }
    QVector<QPointF> corA, corP, preA, preP;
    for(int k = 1; k < c; k++)
    {
        const double u = xm[k], sent = u * mc[k];
        corA << QPointF(u, sent);
        corP << QPointF(xa[k], ac[k] - a0);
        double o, p;
        if(sent <= BMAX && pa(sent, o, p))
        {
            preA << QPointF(u, o);
            preP << QPointF(u, p * 180.0 / M_PI + (ac[k] - a0));
        }
    }
    QVector<QPointF> diag;
    diag << QPointF(0, 0) << QPointF(1.1, 1.1);
    plAm->setNote(QString());
    plAm->setAxes("AM/AM (the last calculation)", "input amplitude (1 = HW peak)", "output",
                  0.0, 1.1, 0.0, std::min(1.6, std::ceil(ymax * 10.0) / 10.0), 0.1, 0.1);
    plAm->setSeries({ { diag, QColor("#505050"), false, QString() },
                      { am, QColor("#9a9a9a"), true, "PA measured" },
                      { corA, QColor("#5aa0ff"), false, "predistortion: sent vs wanted" },
                      { preA, QColor("#60d060"), false, "PA + predistortion (predicted)" } });
    // AM/PM: the scale from the data (at least +-5 deg)
    double pmax = 5.0;
    for(const QPointF &q : pm)
        pmax = std::max(pmax, std::fabs(q.y()));
    for(const QPointF &q : corP)
        pmax = std::max(pmax, std::fabs(q.y()));
    pmax = std::min(90.0, std::ceil(pmax / 5.0) * 5.0);
    plPm->setNote(QString());
    plPm->setAxes("AM/PM (the last calculation)", "input amplitude (1 = HW peak)", "phase, deg",
                  0.0, 1.1, -pmax, pmax, 0.1, pmax >= 20 ? 10.0 : (pmax >= 10 ? 5.0 : 1.0));
    QVector<QPointF> zero;
    zero << QPointF(0, 0) << QPointF(1.1, 0);
    plPm->setSeries({ { zero, QColor("#505050"), false, QString() },
                      { pm, QColor("#9a9a9a"), true, "PA measured" },
                      { corP, QColor("#5aa0ff"), false, "predistortion" },
                      { preP, QColor("#60d060"), false, "sum (predicted)" } });
}

// in place, n a power of 2
static void fft(std::vector<std::complex<double> > &a)
{
    const size_t n = a.size();
    for(size_t i = 1, j = 0; i < n; i++)
    {
        size_t bit = n >> 1;
        for(; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if(i < j)
            std::swap(a[i], a[j]);
    }
    for(size_t len = 2; len <= n; len <<= 1)
    {
        const double ang = -2.0 * M_PI / len;
        const std::complex<double> wl(std::cos(ang), std::sin(ang));
        for(size_t i = 0; i < n; i += len)
        {
            std::complex<double> w(1.0, 0.0);
            for(size_t k = 0; k < len / 2; k++)
            {
                const std::complex<double> u = a[i + k], v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
                w *= wl;
            }
        }
    }
}

void PsWindow::updateSpectrum()
{
    std::vector<float> tx, rx;
    double age = 0;
    if(!ps->spectrumPairs(tx, rx, age))
    {
        plSpec->setSeries({});
        plSpec->setNote("no feedback yet: transmit with PS on");
        return;
    }
    const int N = PsUnit::SPEC_N;
    // Blackman-Harris 4-term
    std::vector<double> w(N);
    for(int i = 0; i < N; i++)
    {
        const double a = 2.0 * M_PI * i / (N - 1);
        w[i] = 0.35875 - 0.48829 * std::cos(a) + 0.14128 * std::cos(2 * a) - 0.01168 * std::cos(3 * a);
    }
    auto spec = [&](const std::vector<float> &v) {
        std::vector<std::complex<double> > a(N);
        for(int i = 0; i < N; i++)
            a[i] = std::complex<double>(v[2 * i], v[2 * i + 1]) * w[i];
        fft(a);
        std::vector<double> p(N);
        double mx = 1e-30;
        for(int i = 0; i < N; i++)
        {
            p[i] = std::norm(a[i]);
            mx = std::max(mx, p[i]);
        }
        QVector<QPointF> pts;
        pts.reserve(N);
        for(int k = 0; k < N; k++)
        {
            const int i = (k + N / 2) % N;              // -fs/2 .. +fs/2
            const double f = (k - N / 2) * 48.0 / N;    // kHz
            if(f < -12.0 || f > 12.0)
                continue;
            pts << QPointF(f, 10.0 * std::log10(std::max(p[i] / mx, 1e-12)));
        }
        return pts;
    };
    plSpec->setSeries({ { spec(tx), QColor("#808080"), false, "sent (reference)" },
                        { spec(rx), QColor("#ffd24a"), false, "feedback" } });
    plSpec->setNote(age > 2000.0 ? QString("the last transmission (%1 s ago)").arg(age / 1000.0, 0, 'f', 0) : QString());
}
