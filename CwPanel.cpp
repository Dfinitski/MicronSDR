// CW messages panel: see CwPanel.h
#include "CwPanel.h"
#include "Theme.h"
#include <QStyle>
#include "CwSender.h"
#include <QPushButton>
#include <QLineEdit>
#include <QGridLayout>
#include <QSettings>
#include <QDir>
#include <QToolTip>
#include <QStyle>

static QString iniPath() { return QDir::homePath() + "/MicronSDR/Options.ini"; }

CwPanel::CwPanel(CwSender *sender, QWidget *parent)
    : QWidget(parent), snd(sender), curMacro(-1), sentPos(0)
{
    setObjectName("CwPanel");
    setAttribute(Qt::WA_StyledBackground, true);
    setStyleSheet(Theme::styleSheet(":/styles/strips.qss"));   // the theme (v321; was a grey sheet here)
    // 3 px above and below the text, 3 px between the rows
    const int h = fontMetrics().height() + 6;
    QGridLayout *g = new QGridLayout(this);
    g->setContentsMargins(3, 3, 3, 3);
    g->setHorizontalSpacing(3);
    g->setVerticalSpacing(3);
    setFixedHeight(2 * h + 3 + 6 + 1);      // + the top line
    const QString tip = "{MYCALL} - the callsign of the FT window settings; <AR> <SK> <BT> <KN> - prosigns";
    for(int i = 0; i < MACROS; i++)
    {
        const int row = i / 5, col = 2 * (i % 5);
        pb[i] = new QPushButton(QString("M%1").arg(i + 1), this);
        pb[i]->setCheckable(true);
        pb[i]->setFocusPolicy(Qt::NoFocus);
        pb[i]->setFixedSize(fontMetrics().horizontalAdvance("M10") + 14, h);
        pb[i]->setToolTip("Send this macro (lit while it goes out; click again: stop)");
        le[i] = new QLineEdit(this);
        le[i]->setFixedHeight(h);
        le[i]->setToolTip(tip);
        g->addWidget(pb[i], row, col);
        g->addWidget(le[i], row, col + 1);
        g->setColumnStretch(col + 1, 1);
        connect(pb[i], &QPushButton::clicked, this, [this, i]() { sendMacro(i); });
        connect(le[i], &QLineEdit::editingFinished, this, [this, i]() { if(i != curMacro) saveMacro(i); });
        connect(le[i], &QLineEdit::returnPressed, this, [this, i]() { le[i]->clearFocus(); });
    }
    connect(snd, &CwSender::busyChanged, this, &CwPanel::onBusy, Qt::QueuedConnection);
    connect(snd, &CwSender::sent, this, &CwPanel::onSent, Qt::QueuedConnection);
    loadSettings();
}

void CwPanel::loadSettings()
{
    QSettings s(iniPath(), QSettings::IniFormat);
    s.beginGroup("CW_Macro");
    static const char *defText[MACROS] = {
        "CQ CQ CQ DE {MYCALL} {MYCALL} {MYCALL} K", "{MYCALL}", "5NN", "TU 73", "QRZ?",
        "", "", "", "", "" };
    for(int i = 0; i < MACROS; i++)
        le[i]->setText(s.value(QString("M%1").arg(i + 1), QString::fromLatin1(defText[i])).toString());
    s.endGroup();
}

void CwPanel::saveMacro(int i)
{
    QSettings s(iniPath(), QSettings::IniFormat);
    s.beginGroup("CW_Macro");
    s.setValue(QString("M%1").arg(i + 1), le[i]->text());
    s.endGroup();
}

void CwPanel::light(int i)
{
    for(int k = 0; k < MACROS; k++)
        pb[k]->setChecked(k == i);
}

void CwPanel::stop()
{
    snd->abort();                   // busyChanged(false) -> onBusy: the light off, MOX off
}

void CwPanel::sendMacro(int i)
{
    if(i < 0 || i >= MACROS)
        return;
    if(curMacro == i)
    {
        light(i);                   // stays lit until it has stopped
        stop();
        return;
    }
    const QString why = canSend ? canSend() : QString();
    QString t = le[i]->text().trimmed().toUpper();
    if(why.isEmpty() && t.contains("{MYCALL}"))
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        t.replace("{MYCALL}", s.value("FT/MyCall").toString().trimmed().toUpper());
    }
    if(!why.isEmpty() || t.trimmed().isEmpty())
    {
        light(curMacro);
        if(!why.isEmpty())
            QToolTip::showText(pb[i]->mapToGlobal(QPoint(0, -30)), why, pb[i]);
        return;
    }
    if(curMacro >= 0)
    {
        snd->abort();               // another macro: this one instead (MOX stays on)
        endSending();
    }
    else if(txOn && !txOn())
    {
        light(-1);
        QToolTip::showText(pb[i]->mapToGlobal(QPoint(0, -30)), "MOX could not be switched on", pb[i]);
        return;
    }
    curMacro = i;
    light(i);
    showSending(i, t);
    snd->send(t + " ");
}

// the field of the macro going out: the text as sent, read only; the part gone out lit (the
// selection colour), see onSent
void CwPanel::showSending(int i, const QString &t)
{
    le[i]->clearFocus();
    le[i]->blockSignals(true);
    le[i]->setReadOnly(true);
    le[i]->setProperty("sending", true);
    le[i]->style()->unpolish(le[i]);
    le[i]->style()->polish(le[i]);
    origText = le[i]->text();
    sendText = t;
    sentPos = 0;
    le[i]->setText(t);
    le[i]->setCursorPosition(0);
    le[i]->deselect();
}

// back to the macro text as written
void CwPanel::endSending()
{
    if(curMacro < 0)
        return;
    QLineEdit *e = le[curMacro];
    e->setText(origText);
    e->setReadOnly(false);
    e->setProperty("sending", false);
    e->style()->unpolish(e);
    e->style()->polish(e);
    e->setCursorPosition(0);
    e->blockSignals(false);
    sendText.clear();
    sentPos = 0;
}

// a character (or a prosign) has gone out: lit up to it
void CwPanel::onSent(QString item)
{
    if(curMacro < 0 || sendText.isEmpty())
        return;
    int p = sentPos;
    while(p < sendText.size() && sendText.at(p).isSpace())
        p++;
    if(sendText.mid(p).startsWith(item))
        p += item.size();
    else
    {
        const int f = sendText.indexOf(item, p);
        if(f < 0)
            return;
        p = f + item.size();
    }
    sentPos = p;
    QLineEdit *e = le[curMacro];
    e->setSelection(0, sentPos);          // the cursor at its end: a long text scrolls with it
}

void CwPanel::onBusy(bool on)
{
    if(on || snd->busy())
        return;
    // the sender is idle: the macro has gone out or was stopped
    endSending();
    curMacro = -1;
    light(-1);
    if(txOff)
        txOff();
}
