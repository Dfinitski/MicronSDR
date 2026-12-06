/*
 * This file is part of MicronSDR, a modified version of ExpertSDR
 *
 * MicronSDR is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3, or (at your option)
 * any later version.
 *
 * MicronSDR is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * NrSettingsWindow - the settings of the noise reduction, see NrSettingsWindow.h.
 * The texts of the tool tips follow AetherSDR's (NnrControls.h, AetherDspWidget.cpp).
 */
#include "NrSettingsWindow.h"
#include "Theme.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QRadioButton>
#include <QSlider>
#include <QTabWidget>
#include <QVBoxLayout>
#include <cmath>

NrSettingsWindow::NrSettingsWindow(const NrParams &p, bool wdspExtras, bool wdspMask,
                                   const QString &dfnrWhy, QWidget *parent)
    : QWidget(parent, Qt::Tool), par(p), extras(wdspExtras), maskOk(wdspMask)
{
    setObjectName("nrSettings");
    setWindowTitle("Noise reduction");
    setStyleSheet(Theme::styleSheet(":/styles/nrsettings.qss"));
    QVBoxLayout *v = new QVBoxLayout(this);
    v->setContentsMargins(8, 8, 8, 8);
    v->setSpacing(6);
    tabs = new QTabWidget(this);
    tabs->addTab(buildNnr(), "NNR");
    tabs->addTab(buildDfnr(), "DFNNR");
    tabs->addTab(buildNr2(), "NR2");
    connect(tabs, &QTabWidget::currentChanged, this, [this](int i) {
        if(!tabSilent)
            emit tabChosen(i);
    });
    v->addWidget(tabs);
    if(!dfnrWhy.isEmpty())
    {
        // DFNNR cannot run here: why, on its tab
        QWidget *t = tabs->widget(NrParams::Dfnr);
        QLabel *l = new QLabel("DFNNR is not available: " + dfnrWhy, t);
        l->setObjectName("nrWarning");
        l->setWordWrap(true);
        static_cast<QVBoxLayout *>(t->layout())->insertWidget(0, l);
    }
    // the names of all tabs as wide as the widest: the sliders start at the same place on each
    // (and the values as wide as the widest text of any range: a value does not move its slider);
    // measured with the fonts of the style sheet (polished)
    int nameW = 0, valueW = 0;
    for(const Row &r : std::as_const(rows))
    {
        r.name->ensurePolished();
        r.value->ensurePolished();
        nameW = std::max(nameW, r.name->sizeHint().width());
        const QFontMetrics fm = r.value->fontMetrics();
        valueW = std::max({ valueW, fm.horizontalAdvance(r.text(r.min)),
                            fm.horizontalAdvance(r.text(r.min + r.slider->maximum() * r.step)) });
    }
    for(const Row &r : std::as_const(rows))
    {
        r.name->setMinimumWidth(nameW);
        r.value->setMinimumWidth(valueW + 4);
    }
    refresh();
    setMinimumWidth(420);
    adjustSize();
}

QLabel *NrSettingsWindow::section(const QString &text, QWidget *parent)
{
    QLabel *l = new QLabel(text, parent);
    l->setObjectName("nrSection");
    return l;
}

// a radio button that keeps its whole text (a QRadioButton clips it when the layout is tight)
QRadioButton *NrSettingsWindow::radio(const QString &text, const QString &tip, QWidget *parent)
{
    QRadioButton *b = new QRadioButton(text, parent);
    b->setToolTip(tip);
    b->setMinimumWidth(b->sizeHint().width() + 6);
    return b;
}

QSlider *NrSettingsWindow::addRow(QGridLayout *g, int row, const QString &name, const QString &tip,
                                  double min, double max, double step,
                                  std::function<double(const NrParams &)> get,
                                  std::function<void(NrParams &, double)> set,
                                  std::function<QString(double)> text)
{
    QWidget *w = g->parentWidget();
    QLabel *n = new QLabel(name, w);
    n->setObjectName("nrName");
    QSlider *s = new QSlider(Qt::Horizontal, w);
    s->setRange(0, (int)std::lround((max - min) / step));
    s->setToolTip(tip);
    n->setToolTip(tip);
    QLabel *val = new QLabel(w);
    val->setObjectName("nrValue");
    val->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    g->addWidget(n, row, 0);
    g->addWidget(s, row, 1);
    g->addWidget(val, row, 2);
    Row r { n, s, val, min, step, get, set, text };
    rows << r;
    connect(s, &QSlider::valueChanged, this, [this, r](int pos) {
        const double v = r.min + pos * r.step;
        r.value->setText(r.text(v));
        if(updating)
            return;
        r.set(par, v);
        emitChanged();
    });
    return s;
}

QWidget *NrSettingsWindow::resetButton(int method)
{
    QPushButton *b = new QPushButton("Defaults");
    b->setObjectName("nrReset");
    b->setToolTip("This method back to its defaults");
    connect(b, &QPushButton::clicked, this, [this, method] {
        par.resetMethod(method);
        refresh();
        emitChanged();
    });
    return b;
}

// NNR: the neural NR of WDSP 2.10 (AetherSDR NnrControls.h)
QWidget *NrSettingsWindow::buildNnr()
{
    QWidget *page = new QWidget;
    QVBoxLayout *v = new QVBoxLayout(page);
    v->setContentsMargins(10, 10, 10, 10);
    v->setSpacing(8);

    QHBoxLayout *top = new QHBoxLayout;
    top->addWidget(section("MODEL", page));
    bgModel = new QButtonGroup(page);
    const char *models[] = { "Standard", "Premium" };
    const char *mtips[] = { "The small model of WDSP: the least processor load",
                            "The large model: a bit better, about twice the processor load" };
    for(int i = 0; i < 2; i++)
    {
        QRadioButton *b = radio(models[i], mtips[i], page);
        bgModel->addButton(b, i);
        top->addWidget(b);
    }
    connect(bgModel, &QButtonGroup::idClicked, this, [this](int id) {
        par.nnrModel = id;
        emitChanged();
    });
    top->addStretch(1);
    top->addWidget(resetButton(NrParams::Nnr));
    v->addLayout(top);

    // one grid for both groups: the sliders of the page start at the same place
    QWidget *gw = new QWidget(page);
    QGridLayout *g = new QGridLayout(gw);
    g->setContentsMargins(0, 0, 0, 0);
    g->setHorizontalSpacing(10);
    g->setVerticalSpacing(6);
    g->setColumnStretch(1, 1);
    g->addWidget(section("REDUCTION", gw), 0, 0, 1, 3);
    addRow(g, 1, "Strength",
           "How deep the noise may be suppressed (the mask floor of WDSP, -10 .. -50 dB).\n"
           "Less keeps more of the band noise: on a weak signal the ear decides.\n"
           "38 = -25 dB, the WDSP default.",
           0, 100, 1,
           [](const NrParams &p) { return (double)p.nnrStrength; },
           [](NrParams &p, double v) { p.nnrStrength = (int)std::lround(v); },
           [](double v) {
               NrParams t;
               t.nnrStrength = (int)std::lround(v);
               return QString("%1  (%2 dB)").arg((int)std::lround(v)).arg(t.nnrFloorDb(), 0, 'f', 1);
           });
    QLabel *tun = section("TUNING", gw);
    g->addWidget(tun, 2, 0, 1, 3);
    g->setRowMinimumHeight(2, tun->sizeHint().height() + 8);
    tun->setAlignment(Qt::AlignLeft | Qt::AlignBottom);
    const int firstTuning = rows.size();
    int row = 3;
    addRow(g, row++, "Alpha",
           "Expansion exponent of the bin gains below the knee. 1 = off (the WDSP default).",
           0.0, 4.0, 0.05,
           [](const NrParams &p) { return p.nnrAlpha; },
           [](NrParams &p, double v) { p.nnrAlpha = v; },
           [](double v) { return QString::number(v, 'f', 2); });
    addRow(g, row++, "Knee",
           "Where the expansion starts: the depth below unity gain (10 dB = WDSP default).",
           0.0, 40.0, 0.5,
           [](const NrParams &p) { return p.nnrKnee; },
           [](NrParams &p, double v) { p.nnrKnee = v; },
           [](double v) { return QString::number(v, 'f', 1) + " dB"; });
    addRow(g, row++, "Tau",
           "Time constant of the input level tracking of the model (2 s = WDSP default).",
           0.05, 30.0, 0.05,
           [](const NrParams &p) { return p.nnrTau; },
           [](NrParams &p, double v) { p.nnrTau = v; },
           [](double v) { return QString::number(v, 'f', 2) + " s"; });
    addRow(g, row++, "Max gain",
           "How much one bin may be lifted (12 dB = WDSP default).",
           0.0, 24.0, 0.5,
           [](const NrParams &p) { return p.nnrMaxGain; },
           [](NrParams &p, double v) { p.nnrMaxGain = v; },
           [](double v) { return QString::number(v, 'f', 1) + " dB"; });
    addRow(g, row++, "Attack",
           "Gain smoothing, rising. 0 / 0 = no smoothing (the WDSP default).",
           0.0, 500.0, 5.0,
           [](const NrParams &p) { return p.nnrAttackMs; },
           [](NrParams &p, double v) { p.nnrAttackMs = v; },
           [](double v) { return QString::number(v, 'f', 0) + " ms"; });
    addRow(g, row++, "Release",
           "Gain smoothing, falling. 0 / 0 = no smoothing (the WDSP default).",
           0.0, 500.0, 5.0,
           [](const NrParams &p) { return p.nnrReleaseMs; },
           [](NrParams &p, double v) { p.nnrReleaseMs = v; },
           [](double v) { return QString::number(v, 'f', 0) + " ms"; });
    if(!extras)
    {
        // an older libwdsp.dll: no tuning
        tun->setText("TUNING (libwdsp.dll older than v385: not available)");
        for(int i = firstTuning; i < rows.size(); i++)
            for(QWidget *w : { (QWidget *)rows[i].name, (QWidget *)rows[i].slider, (QWidget *)rows[i].value })
                w->setEnabled(false);
    }
    v->addWidget(gw);
    v->addStretch(1);
    return page;
}

// DFNNR: DeepFilterNet3 (AetherSDR DFNR tab)
QWidget *NrSettingsWindow::buildDfnr()
{
    QWidget *page = new QWidget;
    QVBoxLayout *v = new QVBoxLayout(page);
    v->setContentsMargins(10, 10, 10, 10);
    v->setSpacing(8);
    QHBoxLayout *top = new QHBoxLayout;
    top->addWidget(section("DEEPFILTERNET3", page));
    top->addStretch(1);
    top->addWidget(resetButton(NrParams::Dfnr));
    v->addLayout(top);
    QWidget *gw = new QWidget(page);
    QGridLayout *g = new QGridLayout(gw);
    g->setContentsMargins(0, 0, 0, 0);
    g->setHorizontalSpacing(10);
    g->setColumnStretch(1, 1);
    addRow(g, 0, "Attenuation",
           "The most the noise is attenuated. 0 dB passes everything,\n"
           "100 dB removes as much as the model can (the default).",
           0.0, 100.0, 1.0,
           [](const NrParams &p) { return p.dfnrAttenDb; },
           [](NrParams &p, double v) { p.dfnrAttenDb = v; },
           [](double v) { return QString::number(v, 'f', 0) + " dB"; });
    addRow(g, 1, "Post filter",
           "Post filter: a little more suppression of the residual noise\n"
           "(0 = off, the default; 0.05 .. 0.3 typical).",
           0.0, 0.30, 0.01,
           [](const NrParams &p) { return p.dfnrBeta; },
           [](NrParams &p, double v) { p.dfnrBeta = v; },
           [](double v) { return v <= 0.0 ? QString("off") : QString::number(v, 'f', 2); });
    v->addWidget(gw);
    QLabel *note = new QLabel("DeepFilterNet3 (H. Schroeter), Apache-2.0 / MIT. 40 ms of delay.", page);
    note->setObjectName("nrNote");
    note->setWordWrap(true);
    v->addWidget(note);
    v->addStretch(1);
    return page;
}

// NR2: WDSP EMNR as AetherSDR's ANAN branch (its NR2 tab, the WDSP mode)
QWidget *NrSettingsWindow::buildNr2()
{
    QWidget *page = new QWidget;
    QVBoxLayout *v = new QVBoxLayout(page);
    v->setContentsMargins(10, 10, 10, 10);
    v->setSpacing(8);

    QHBoxLayout *methods = new QHBoxLayout;
    methods->setSpacing(20);
    {
        QVBoxLayout *c = new QVBoxLayout;
        c->setSpacing(6);
        c->addWidget(section("GAIN METHOD", page));
        QGridLayout *gg = new QGridLayout;
        gg->setHorizontalSpacing(14);
        gg->setVerticalSpacing(6);
        bgGain = new QButtonGroup(page);
        const char *names[] = { "Linear", "Log", "Gamma", "Trained" };
        const char *tips[] = {
            "Gaussian speech model optimized for linear amplitude accuracy.",
            "Gaussian speech model optimized for logarithmic amplitude accuracy.",
            "Gamma speech model with soft speech-presence weighting (the default).",
            "Experimental piecewise suppression curve for comparison." };
        for(int i = 0; i < 4; i++)
        {
            QRadioButton *b = radio(names[i], tips[i], page);
            bgGain->addButton(b, i);
            gg->addWidget(b, i / 2, i % 2);
        }
        connect(bgGain, &QButtonGroup::idClicked, this, [this](int id) {
            par.nr2Gain = id;
            updateThreshold();
            emitChanged();
        });
        c->addLayout(gg);
        methods->addLayout(c);
    }
    {
        QVBoxLayout *c = new QVBoxLayout;
        c->setSpacing(6);
        c->addWidget(section("NOISE ESTIMATION", page));
        QGridLayout *gg = new QGridLayout;
        gg->setHorizontalSpacing(14);
        gg->setVerticalSpacing(6);
        bgNpe = new QButtonGroup(page);
        const char *names[] = { "OSMS", "MMSE", "NSTAT" };
        const char *tips[] = {
            "Optimal Smoothing Minimum Statistics: tracks the noise floor with a running minimum\n"
            "(the default).",
            "Minimum Mean Squared Error: minimizes the expected noise estimation error.",
            "Non-stationary estimator for noise that changes over time." };
        for(int i = 0; i < 3; i++)
        {
            QRadioButton *b = radio(names[i], tips[i], page);
            bgNpe->addButton(b, i);
            gg->addWidget(b, i / 2, i % 2);
        }
        connect(bgNpe, &QButtonGroup::idClicked, this, [this](int id) {
            par.nr2Npe = id;
            emitChanged();
        });
        c->addLayout(gg);
        methods->addLayout(c);
    }
    methods->addStretch(1);
    QVBoxLayout *rc = new QVBoxLayout;
    rc->addWidget(resetButton(NrParams::Nr2));
    rc->addStretch(1);
    methods->addLayout(rc);
    v->addLayout(methods);

    // v386: the mask, as AetherSDR's NR2 (its WDSP patches 34 / 35 on EMNR)
    {
        QWidget *mw = new QWidget(page);
        QGridLayout *g = new QGridLayout(mw);
        g->setContentsMargins(0, 0, 0, 0);
        g->setHorizontalSpacing(10);
        g->setVerticalSpacing(6);
        g->setColumnStretch(1, 1);
        QLabel *ms = section(maskOk ? "MASK" : "MASK (libwdsp.dll older than v386: not available)", mw);
        g->addWidget(ms, 0, 0, 1, 3);
        const int first = rows.size();
        addRow(g, 1, "Reduction",
               "Maximum spectral gain. Lower values force deeper reduction;\n"
               "higher values retain more of the input level (1.00 = the default).",
               0.50, 2.00, 0.01,
               [](const NrParams &p) { return p.nr2Reduction; },
               [](NrParams &p, double v) { p.nr2Reduction = v; },
               [](double v) { return QString::number(v, 'f', 2); });
        addRow(g, 2, "Naturalness",
               "Minimum spectral gain. 0.00 permits the gain mask's full suppression;\n"
               "higher values retain more broadband sound to reduce metallic or\n"
               "musical artifacts.",
               0.0, 0.15, 0.01,
               [](const NrParams &p) { return p.nr2Naturalness; },
               [](NrParams &p, double v) { p.nr2Naturalness = v; },
               [](double v) { return QString::number(v, 'f', 2); });
        addRow(g, 3, "Smoothing",
               "Temporal smoothing of the spectral gain mask. Higher values change\n"
               "more slowly and can reduce musical artifacts (0.85 = the default).",
               0.50, 0.98, 0.01,
               [](const NrParams &p) { return p.nr2Smoothing; },
               [](NrParams &p, double v) { p.nr2Smoothing = v; },
               [](double v) { return QString::number(v, 'f', 2); });
        addRow(g, 4, "Voice threshold",
               "Speech-presence threshold of the gain method. Lower values preserve\n"
               "quiet speech but may pass more noise (0.20 = the WDSP default).",
               0.05, 0.50, 0.01,
               [](const NrParams &p) { return p.nr2Threshold; },
               [](NrParams &p, double v) { p.nr2Threshold = v; },
               [](double v) { return QString::number(v, 'f', 2); });
        const Row &th = rows.last();
        thresholdRow << th.name << th.slider << th.value;
        if(!maskOk)
            for(int i = first; i < rows.size(); i++)
                for(QWidget *w : { (QWidget *)rows[i].name, (QWidget *)rows[i].slider, (QWidget *)rows[i].value })
                    w->setEnabled(false);
        v->addWidget(mw);
    }

    v->addWidget(section("POST PROCESSING", page));
    QHBoxLayout *checks = new QHBoxLayout;
    checks->setSpacing(20);
    cbAe = new QCheckBox("AE filter (artifact elimination)", page);
    cbAe->setToolTip("Reduces ringing and musical artifacts typical of frequency-domain noise reduction.");
    connect(cbAe, &QCheckBox::toggled, this, [this](bool on) {
        if(updating)
            return;
        par.nr2Ae = on;
        emitChanged();
    });
    cbFill = new QCheckBox("Noise fill", page);
    cbFill->setToolTip("Mixes noise back into the gaps so the receiver does not sound dead\n"
                       "between syllables, and can let very weak signals through.\n"
                       "Also band-limits the output to the fill band.");
    connect(cbFill, &QCheckBox::toggled, this, [this](bool on) {
        for(QWidget *w : std::as_const(fillRows))
            w->setEnabled(on && extras);
        if(updating)
            return;
        par.nr2Fill = on;
        emitChanged();
    });
    checks->addWidget(cbAe);
    checks->addWidget(cbFill);
    checks->addStretch(1);
    v->addLayout(checks);

    QWidget *gw = new QWidget(page);
    QGridLayout *g = new QGridLayout(gw);
    g->setContentsMargins(0, 0, 0, 0);
    g->setHorizontalSpacing(10);
    g->setColumnStretch(1, 1);
    addRow(g, 0, "Fill level", "How much noise is mixed back in. 0 injects nothing.",
           0.0, 1.0, 0.01,
           [](const NrParams &p) { return p.nr2FillLevel; },
           [](NrParams &p, double v) { p.nr2FillLevel = v; },
           [](double v) { return QString::number(v, 'f', 2); });
    addRow(g, 1, "Fill character",
           "0 = the noise actually removed from this signal\n1 = synthetic white noise",
           0.0, 1.0, 0.01,
           [](const NrParams &p) { return p.nr2FillFactor; },
           [](NrParams &p, double v) { p.nr2FillFactor = v; },
           [](double v) { return QString::number(v, 'f', 2); });
    addRow(g, 2, "Fill bandwidth",
           "The highest frequency the fill covers.\n"
           "THE AUDIO ABOVE IT IS REMOVED while the fill is on: raise it for AM, FM or wide SSB.\n"
           "2871 Hz = the WDSP default band.",
           300.0, 6000.0, 1.0,
           [](const NrParams &p) { return p.nr2FillTaperHz; },
           [](NrParams &p, double v) { p.nr2FillTaperHz = v; },
           [](double v) { return QString::number(v, 'f', 0) + " Hz"; });
    fillRows << gw;
    if(!extras)
    {
        cbFill->setEnabled(false);
        cbFill->setToolTip("libwdsp.dll is older than v385: no noise fill");
    }
    v->addWidget(gw);
    v->addStretch(1);
    return page;
}

void NrSettingsWindow::refresh()
{
    updating = true;
    for(const Row &r : std::as_const(rows))
    {
        const int pos = (int)std::lround((r.get(par) - r.min) / r.step);
        r.slider->setValue(pos);
        r.value->setText(r.text(r.min + r.slider->value() * r.step));
    }
    bgModel->button(par.nnrModel)->setChecked(true);
    bgGain->button(par.nr2Gain)->setChecked(true);
    bgNpe->button(par.nr2Npe)->setChecked(true);
    updateThreshold();
    cbAe->setChecked(par.nr2Ae);
    cbFill->setChecked(par.nr2Fill);
    for(QWidget *w : std::as_const(fillRows))
        w->setEnabled(par.nr2Fill && extras);
    updating = false;
}

void NrSettingsWindow::setParams(const NrParams &p)
{
    par = p;
    refresh();
}

void NrSettingsWindow::selectMethod(int method)
{
    tabSilent = true;
    tabs->setCurrentIndex(std::clamp(method, 0, 2));
    tabSilent = false;
}

// v387: the window opens on the tab of the chosen method
void NrSettingsWindow::showMethod(int method)
{
    selectMethod(method);
    show();
    raise();
    activateWindow();
}

void NrSettingsWindow::emitChanged()
{
    if(updating)
        return;
    par.clamp();
    emit changed(par);
}

// Voice Threshold: the Linear, Gamma and Trained methods of WDSP's EMNR use it, Log does not
// (as AetherSDR, build 984)
void NrSettingsWindow::updateThreshold()
{
    const bool on = maskOk && par.nr2Gain != 1;
    const QString tip = !maskOk ? QString("libwdsp.dll is older than v386: no NR2 mask controls")
                      : on ? QString("Speech-presence threshold used by this gain method. Lower values\n"
                                     "preserve quiet speech but may pass more noise.")
                           : QString("Voice Threshold does not affect the selected gain method (Log).");
    for(QWidget *w : std::as_const(thresholdRow))
    {
        w->setEnabled(on);
        w->setToolTip(tip);
    }
}
