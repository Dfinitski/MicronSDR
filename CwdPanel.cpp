// CW decoder panel: see CwdPanel.h
#include "CwdPanel.h"
#include "Theme.h"
#include <QStyle>
#include "CwDecoder.h"
#include <QLineEdit>
#include <QPushButton>
#include <QLabel>
#include <QSpinBox>
#include <QHBoxLayout>
#include <QSettings>
#include <QDir>
#include <QToolButton>
#include <QMenu>
#include <QAction>
#include <QActionGroup>
#include <QCoreApplication>
#include <QFile>
#include <QToolTip>
#include "CwDecCore.h"

static QString iniPath() { return QDir::homePath() + "/MicronSDR/Options.ini"; }
static const int KEEP = 2000;           // characters kept

CwdPanel::CwdPanel(CwDecoder *d, QWidget *parent)
    : QWidget(parent), dec(d), type(CwDecCore::GGM), cwPitch(600)
{
    setObjectName("CwdPanel");
    setAttribute(Qt::WA_StyledBackground, true);
    setStyleSheet(Theme::styleSheet(":/styles/strips.qss"));   // the theme (v321; was a grey sheet here)
    const int h = fontMetrics().height() + 6;
    QHBoxLayout *hb = new QHBoxLayout(this);
    hb->setContentsMargins(3, 3, 3, 3);
    hb->setSpacing(3);
    setFixedHeight(h + 6 + 1);

    leText = new QLineEdit(this);
    leText->setReadOnly(true);
    leText->setFocusPolicy(Qt::ClickFocus);
    leText->setFixedHeight(h);
    leText->setToolTip("The decoded CW");
    hb->addWidget(leText, 1);

    tbType = new QToolButton(this);
    tbType->setFocusPolicy(Qt::NoFocus);
    tbType->setFixedHeight(h);
    tbType->setPopupMode(QToolButton::InstantPopup);
    tbType->setToolTip("The decoder type:\n"
                       "GGM - ggmorse: Goertzel, the tone by FFT, the speed by a cost function (3 s window)\n"
                       "DFT - the tone mixed down, a matched filter (0.6 dot), an adaptive trigger, AFC\n"
                       "DeepCW - a neural network (DeepCW, ONNX Runtime): the most sensitive;\n"
                       "  the grey characters are provisional (the last second)");
    {
        QMenu *m = new QMenu(tbType);
        QAction *a1 = m->addAction("GGM");
        QAction *a2 = m->addAction("DFT");
        QAction *a3 = m->addAction("DeepCW");
        a1->setCheckable(true);
        a2->setCheckable(true);
        a3->setCheckable(true);
        QActionGroup *ag = new QActionGroup(m);
        ag->addAction(a1);
        ag->addAction(a2);
        ag->addAction(a3);
        a1->setData((int)CwDecCore::GGM);
        a2->setData((int)CwDecCore::DFT);
        a3->setData((int)CwDecCore::DEEP);
        // DeepCW: onnxruntime.dll, model.onnx, model.onnx.json next to the program
        const QString dir = QCoreApplication::applicationDirPath();
        QStringList miss;
        for(const char *f : { "onnxruntime.dll", "model.onnx", "model.onnx.json" })
            if(!QFile::exists(dir + "/" + f))
                miss << f;
#ifndef Q_OS_WIN
        miss.removeAll("onnxruntime.dll");
#endif
        deepOk = miss.isEmpty();
        a3->setEnabled(deepOk);
        if(!deepOk)
            a3->setText("DeepCW (missing: " + miss.join(", ") + ")");
        connect(m, &QMenu::triggered, this, [this](QAction *a) { setType(a->data().toInt()); save(); });
        tbType->setMenu(m);
    }
    hb->addWidget(tbType);

    pbAuto = new QPushButton("AUTO", this);
    pbAuto->setCheckable(true);
    pbAuto->setFocusPolicy(Qt::NoFocus);
    pbAuto->setFixedHeight(h);
    pbAuto->setToolTip("On: the decoder finds the tone itself (300 .. 1200 Hz)\n"
                       "Off: the CW pitch of the main window");
    hb->addWidget(pbAuto);

    auto mkLabel = [&](const QString &w, const QString &tip) {
        QLabel *l = new QLabel(this);
        l->setFixedHeight(h);
        l->setMinimumWidth(fontMetrics().horizontalAdvance(w) + 6);
        l->setAlignment(Qt::AlignCenter);
        l->setToolTip(tip);
        hb->addWidget(l);
        return l;
    };
    lbPitch = mkLabel("0000 Hz", "The tone decoded");
    lbWpm = mkLabel("00 WPM", "The speed found");

    sbSql = new QSpinBox(this);
    sbSql->setRange(0, 30);
    sbSql->setPrefix("SQL ");
    sbSql->setSuffix(" dB");
    sbSql->setFixedHeight(h);
    sbSql->setToolTip("Squelch: the contrast of the tone (key down against key up) a signal needs\n"
                      "to be decoded, dB; 0: off (the noise then makes E, T, I ...)");
    hb->addWidget(sbSql);

    lbLevel = mkLabel("00 dB", "The contrast of the tone now (green: above the squelch)");

    pbClr = new QPushButton("CLR", this);
    pbClr->setFocusPolicy(Qt::NoFocus);
    pbClr->setFixedHeight(h);
    pbClr->setToolTip("Clear the text");
    hb->addWidget(pbClr);

    QSettings s(iniPath(), QSettings::IniFormat);
    s.beginGroup("CW_Decoder");
    pbAuto->setChecked(s.value("AutoPitch", true).toBool());
    const int t0 = s.value("Type", (int)CwDecCore::GGM).toInt();
    sqlGgm = qBound(0, s.value("Sql", 10).toInt(), 30);
    trgDft = qBound(0, s.value("Trg", 13).toInt(), 30);
    s.endGroup();

    connect(pbAuto, &QPushButton::toggled, this, [this](bool) { applyPitch(); save(); });
    connect(sbSql, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int v) {
        (type == CwDecCore::DFT ? trgDft : sqlGgm) = v;
        dec->setSquelch((float)v);
        save();
    });
    connect(pbClr, &QPushButton::clicked, this, [this]() { all.clear(); prov.clear(); leText->clear(); });
    connect(dec, &CwDecoder::text, this, &CwdPanel::onText, Qt::QueuedConnection);
    connect(dec, &CwDecoder::state, this, &CwdPanel::onState, Qt::QueuedConnection);
    connect(dec, &CwDecoder::provisional, this, [this](QString s) { prov = s; showText(); }, Qt::QueuedConnection);
    connect(dec, &CwDecoder::typeError, this, [this](int, QString err) {
        setType(CwDecCore::GGM);
        QToolTip::showText(tbType->mapToGlobal(QPoint(0, -40)), "DeepCW: " + err, tbType, QRect(), 8000);
    }, Qt::QueuedConnection);
    setType((t0 == CwDecCore::DFT || (t0 == CwDecCore::DEEP && deepOk)) ? t0 : (int)CwDecCore::GGM);
    applyPitch();
    onState(0.0f, 0.0f, 0.0f, false);
}

void CwdPanel::save()
{
    QSettings s(iniPath(), QSettings::IniFormat);
    s.beginGroup("CW_Decoder");
    s.setValue("Type", type);
    s.setValue("AutoPitch", pbAuto->isChecked());
    s.setValue("Sql", sqlGgm);
    s.setValue("Trg", trgDft);
    s.endGroup();
}

void CwdPanel::setOn(bool on)
{
    setVisible(on);
    dec->setActive(on);
}

void CwdPanel::setCwPitch(int hz)
{
    cwPitch = hz;
    applyPitch();
}

void CwdPanel::setType(int t)
{
    type = t;
    tbType->setText(t == CwDecCore::DFT ? "DFT" : t == CwDecCore::DEEP ? "DeepCW" : "GGM");
    // the level: GGM - the squelch after the decoder (SQL); DFT - the trigger of its key (TRG),
    // the key-down threshold above the noise: it is the squelch of DFT itself; each kept
    sbSql->blockSignals(true);
    if(t == CwDecCore::DFT)
    {
        sbSql->setPrefix("TRG ");
        sbSql->setValue(trgDft);
        sbSql->setToolTip("Trigger: how far above the noise the tone must rise for the key down, dB\n"
                          "(13: few letters from the noise; 11: weaker signals read, more noise letters)");
    }
    else
    {
        sbSql->setPrefix("SQL ");
        sbSql->setValue(sqlGgm);
        sbSql->setToolTip("Squelch: the contrast of the tone (key down against key up) a signal needs\n"
                          "to be decoded, dB; 0: off (the noise then makes E, T, I ...)");
    }
    sbSql->blockSignals(false);
    dec->setSquelch((float)sbSql->value());
    prov.clear();
    // DeepCW: no squelch and no tone setting (the model is quiet on noise and looks at the
    // whole 400 .. 1200 Hz itself) - SQL and AUTO dimmed
    sbSql->setEnabled(t != CwDecCore::DEEP);
    pbAuto->setEnabled(t != CwDecCore::DEEP);
    for(QAction *a : tbType->menu()->actions())
        a->setChecked(a->data().toInt() == t);
    dec->setType(t);
}

void CwdPanel::applyPitch()
{
    dec->setCwPitch((float)qBound(300, cwPitch, 1200));
    dec->setPitch(pbAuto->isChecked() ? -1.0f : (float)qBound(300, cwPitch, 1200));
}

void CwdPanel::onText(QString s)
{
    for(QChar c : s)
    {
        if(c == ' ' && (all.isEmpty() || all.endsWith(' ')))
            continue;                   // one space between the words
        all += c;
    }
    if(all.size() > KEEP)
        all.remove(0, all.size() - KEEP);
    showText();
}

// the final text, then (DeepCW) the provisional characters in grey: shown as the selection,
// whose colours the style sheet makes grey on the field colour
void CwdPanel::showText()
{
    QString p = prov;
    if(p.startsWith(' ') && (all.isEmpty() || all.endsWith(' ')))
        p.remove(0, 1);
    leText->setText(all + p);
    if(p.isEmpty())
        leText->setCursorPosition(leText->text().size());
    else
        leText->setSelection(all.size(), p.size());     // the cursor at its end: the newest in view
}

void CwdPanel::onState(float pitchHz, float wpm, float contrastDb, bool open)
{
    lbPitch->setText(pitchHz > 0.0f ? QString("%1 Hz").arg(qRound(pitchHz)) : QString("--- Hz"));
    lbWpm->setText((open || type == CwDecCore::DEEP) && wpm > 0.0f ? QString("%1 WPM").arg(qRound(wpm)) : QString("-- WPM"));
    lbLevel->setText(QString("%1 dB").arg(qRound(contrastDb)));
    if(lbLevel->property("open").toBool() != open || !lbLevel->property("open").isValid())
    {
        lbLevel->setProperty("open", open);     // its colour: styles/strips.qss
        lbLevel->style()->unpolish(lbLevel);
        lbLevel->style()->polish(lbLevel);
    }
}
