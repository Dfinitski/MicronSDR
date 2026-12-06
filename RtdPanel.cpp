// RTTY decoder panel: see RtdPanel.h
#include "RtdPanel.h"
#include "Theme.h"
#include <QStyle>
#include "RttyDecoder.h"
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
#include <QCoreApplication>
#include <QFile>
#include <QToolTip>
#include <QActionGroup>

static QString iniPath() { return QDir::homePath() + "/MicronSDR/Options.ini"; }
static const int KEEP = 3000;           // characters kept
static const float OPEN_DB = 8.0f;      // the level of a signal (green)

RtdPanel::RtdPanel(RttyDecoder *d, QWidget *parent)
    : QWidget(parent), dec(d)
{
    setObjectName("RtdPanel");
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
    leText->setToolTip("The decoded RTTY (the grey characters: the last second, provisional)");
    hb->addWidget(leText, 1);

    tbType = new QToolButton(this);
    tbType->setFocusPolicy(Qt::NoFocus);
    tbType->setFixedHeight(h);
    tbType->setPopupMode(QToolButton::InstantPopup);
    tbType->setText("DeepRTTY");
    tbType->setToolTip("The decoder: DeepRTTY, a neural network (ONNX Runtime), 45.45 baud, 170 Hz shift -\n"
                       "about 4 dB more sensitive than fldigi / MMTTY");
    {
        QMenu *m = new QMenu(tbType);
        QAction *info = m->addAction("DeepRTTY: 45.45 baud, 170 Hz shift");
        info->setEnabled(false);
        m->addSeparator();
        aUsos = m->addAction("USOS: letters again after a space");
        aUsos->setCheckable(true);
        m->addSeparator();
        QMenu *mf = m->addMenu("Receiver filter (DIGU)");
        QActionGroup *ag = new QActionGroup(mf);
        for(int w : { 300, 500, 1000, 0 })
        {
            QAction *a = mf->addAction(w ? QString("%1 Hz around the centre").arg(w) : QString("Not touched (as it is)"));
            a->setCheckable(true);
            a->setData(w);
            ag->addAction(a);
        }
        connect(mf, &QMenu::triggered, this, [this](QAction *a) {
            filterW = a->data().toInt();
            applyFilter();
            save();
        });
        filterMenu = mf;
        const QString dir = QCoreApplication::applicationDirPath();
        QStringList miss;
        for(const char *f : { "onnxruntime.dll", "deeprtty.onnx", "deeprtty.onnx.json" })
            if(!QFile::exists(dir + "/" + f))
                miss << f;
#ifndef Q_OS_WIN
        miss.removeAll("onnxruntime.dll");
#endif
        modelOk = miss.isEmpty();
        if(!modelOk)
        {
            m->addSeparator();
            m->addAction("Missing next to the program: " + miss.join(", "))->setEnabled(false);
            tbType->setText("DeepRTTY !");
        }
        tbType->setMenu(m);
    }
    hb->addWidget(tbType);

    sbCentre = new QSpinBox(this);
    sbCentre->setRange(300, 3200);
    sbCentre->setSingleStep(5);
    sbCentre->setSuffix(" Hz");
    sbCentre->setFixedHeight(h);
    sbCentre->setToolTip("The centre of the RTTY signal: the middle between mark and space, audio Hz\n"
                         "(LSB, mark 2125 / space 2295: 2210). A click on the panorama tunes the signal here");
    hb->addWidget(sbCentre);

    pbRev = new QPushButton("REV", this);
    pbRev->setCheckable(true);
    pbRev->setFocusPolicy(Qt::NoFocus);
    pbRev->setFixedHeight(h);
    pbRev->setToolTip("Mark and space swapped. The sideband is taken from the mode (USB / DIGU: the\n"
                      "mark is the higher tone, LSB / DIGL: the lower); REV for a station sending reversed");
    hb->addWidget(pbRev);

    lbLevel = new QLabel(this);
    lbLevel->setFixedHeight(h);
    lbLevel->setMinimumWidth(fontMetrics().horizontalAdvance("00 dB") + 6);
    lbLevel->setAlignment(Qt::AlignCenter);
    lbLevel->setToolTip("The level, as in the CW decoder: the contrast of the mark and of the space (keyed\n"
                        "against not keyed, the last 3 s), the weaker one, dB. Noise alone: about 6;\n"
                        "green from 8 (a signal); a clean one 15 .. 25");
    hb->addWidget(lbLevel);

    pbClr = new QPushButton("CLR", this);
    pbClr->setFocusPolicy(Qt::NoFocus);
    pbClr->setFixedHeight(h);
    pbClr->setToolTip("Clear the text");
    hb->addWidget(pbClr);

    QSettings s(iniPath(), QSettings::IniFormat);
    s.beginGroup("RTTY_Decoder");
    // the centre set ("Centre" of old could hold one found by the removed AUTO: not taken)
    sbCentre->setValue(qBound(300, s.value("CentreSet", 2210).toInt(), 3200));
    s.remove("Centre");
    s.remove("Auto");
    pbRev->setChecked(s.value("Rev", false).toBool());
    aUsos->setChecked(s.value("Usos", true).toBool());
    filterW = s.value("FilterWidth", 500).toInt();
    if(filterW != 0 && filterW != 300 && filterW != 1000)
        filterW = 500;
    s.endGroup();
    filterC = sbCentre->value();
    for(QAction *a : filterMenu->actions())
        a->setChecked(a->data().toInt() == filterW);

    dec->setCentre((float)sbCentre->value());
    dec->setUsos(aUsos->isChecked());
    applyInvert();

    connect(sbCentre, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int v) {
        dec->setCentre((float)v);
        filterC = v;                    // the receiver filter follows it
        applyFilter();
        save();
    });
    connect(pbRev, &QPushButton::toggled, this, [this](bool) { applyInvert(); save(); });
    connect(aUsos, &QAction::toggled, this, [this](bool on) { dec->setUsos(on); save(); });
    connect(pbClr, &QPushButton::clicked, this, [this]() { all.clear(); prov.clear(); leText->clear(); });
    connect(dec, &RttyDecoder::text, this, &RtdPanel::onText, Qt::QueuedConnection);
    connect(dec, &RttyDecoder::state, this, &RtdPanel::onState, Qt::QueuedConnection);
    connect(dec, &RttyDecoder::provisional, this, [this](QString s) { prov = s; showText(); }, Qt::QueuedConnection);
    connect(dec, &RttyDecoder::error, this, [this](QString err) {
        tbType->setText("DeepRTTY !");
        QToolTip::showText(tbType->mapToGlobal(QPoint(0, -40)), "DeepRTTY: " + err, tbType, QRect(), 10000);
    }, Qt::QueuedConnection);
    onState(0.0f, -99.0f);
}

void RtdPanel::save()
{
    QSettings s(iniPath(), QSettings::IniFormat);
    s.beginGroup("RTTY_Decoder");
    s.setValue("CentreSet", filterC);   // the centre set
    s.setValue("Rev", pbRev->isChecked());
    s.setValue("Usos", aUsos->isChecked());
    s.setValue("FilterWidth", filterW);
    s.endGroup();
}

// the receiver filter (the main window)
void RtdPanel::applyFilter()
{
    if(on)
        emit filterChanged(filterC, filterW);
}

void RtdPanel::setOn(bool o)
{
    on = o;
    setVisible(o);
    if(o)
    {
        // the centre set (the filter, the lines, the click tuning)
        sbCentre->blockSignals(true);
        sbCentre->setValue(filterC);
        sbCentre->blockSignals(false);
        dec->setCentre((float)filterC);
        applyFilter();                  // the receiver into DIGU with the filter
    }
    dec->setActive(o);
}

void RtdPanel::setSideband(bool u)
{
    usb = u;
    applyInvert();
}

// the model wants the mark below the space (as in LSB): mirrored in USB, once more with REV
void RtdPanel::applyInvert()
{
    dec->setInvert(usb != pbRev->isChecked());
}

void RtdPanel::onText(QString s)
{
    for(QChar c : s)
    {
        if(c == '\n')
            c = ' ';                    // one line: CR / LF as a space
        if(c == ' ' && (all.isEmpty() || all.endsWith(' ')))
            continue;
        all += c;
    }
    if(all.size() > KEEP)
        all.remove(0, all.size() - KEEP);
    showText();
}

// the final text, then the provisional characters in grey (shown as the selection, whose colours
// the style sheet makes grey on the field colour)
void RtdPanel::showText()
{
    QString p = prov;
    p.replace('\n', ' ');
    if(p.startsWith(' ') && (all.isEmpty() || all.endsWith(' ')))
        p.remove(0, 1);
    leText->setText(all + p);
    if(p.isEmpty())
        leText->setCursorPosition(leText->text().size());
    else
        leText->setSelection(all.size(), p.size());
}

void RtdPanel::onState(float, float levelDb)
{
    const bool open = levelDb >= OPEN_DB;
    lbLevel->setText(levelDb > -50.0f ? QString("%1 dB").arg(qRound(levelDb)) : QString("-- dB"));
    if(lbLevel->property("open").toBool() != open || !lbLevel->property("open").isValid())
    {
        lbLevel->setProperty("open", open);     // its colour: styles/strips.qss
        lbLevel->style()->unpolish(lbLevel);
        lbLevel->style()->polish(lbLevel);
    }
}
