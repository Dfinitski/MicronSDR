// FreeDV free text panel: see FdvPanel.h
#include "FdvPanel.h"
#include "Theme.h"
#include <QStyle>
#include <QLineEdit>
#include <QLabel>
#include <QHBoxLayout>
#include <QRegularExpressionValidator>

static const int MAXLEN = 60;

FdvPanel::FdvPanel(QWidget *parent)
    : QWidget(parent)
{
    setObjectName("FdvPanel");
    setAttribute(Qt::WA_StyledBackground, true);
    setStyleSheet(Theme::styleSheet(":/styles/strips.qss"));   // the theme (v321; was a grey sheet here)
    const int h = fontMetrics().height() + 6;
    QHBoxLayout *hb = new QHBoxLayout(this);
    hb->setContentsMargins(3, 3, 3, 3);
    hb->setSpacing(3);
    setFixedHeight(h + 6 + 1);

    QLabel *lr = new QLabel("RX:", this);
    lr->setFixedHeight(h);
    hb->addWidget(lr);
    leRx = new QLineEdit(this);
    leRx->setReadOnly(true);
    leRx->setFocusPolicy(Qt::NoFocus);
    leRx->setFixedHeight(h);
    leRx->setToolTip("The free text received (1600 / 700D / 700E, up to 60 characters); cleared when a\n"
                     "new reception or a new message starts");
    hb->addWidget(leRx, 1);

    hb->addSpacing(6);
    QLabel *lt = new QLabel("TX:", this);
    lt->setFixedHeight(h);
    hb->addWidget(lt);
    leTx = new QLineEdit(this);
    leTx->setFixedHeight(h);
    leTx->setFocusPolicy(Qt::ClickFocus);
    leTx->setMaxLength(MAXLEN);
    leTx->setValidator(new QRegularExpressionValidator(QRegularExpression("[\\x20-\\x7E]{0,60}"), leTx));
    hb->addWidget(leTx, 1);                 // the same stretch: both fields the same width

    connect(leTx, &QLineEdit::textEdited, this, [this](const QString &t) { emit textEdited(t); });
    connect(leTx, &QLineEdit::returnPressed, leTx, &QLineEdit::clearFocus);
    updateTx();
}

void FdvPanel::setOn(bool on)
{
    setVisible(on);
}

void FdvPanel::setText(const QString &t)
{
    leTx->setText(t.left(MAXLEN));
}

QString FdvPanel::text() const
{
    return leTx->text();
}

void FdvPanel::setTx(bool tx)
{
    if(tx == txNow)
        return;
    txNow = tx;
    if(tx)
        leTx->clearFocus();
    updateTx();
}

void FdvPanel::setTextChannel(bool ok)
{
    textOk = ok;
    updateTx();
}

void FdvPanel::updateTx()
{
    leTx->setReadOnly(txNow);
    leTx->setEnabled(textOk);
    leTx->setToolTip(!textOk ? QString("libfdv.dll is old (no text channel): the new one from FreeDV_src")
                     : txNow ? QString("Transmitting: the text is sent now, it can be changed after the transmission")
                             : QString("The free text (any ASCII, up to 60), sent over and over during the\n"
                                       "transmission on the text channel (about 3 characters a second)"));
}

void FdvPanel::addReceived(const QString &s)
{
    for(QChar c : s)
    {
        if(c == '\n' || c == '\r')
        {
            newMsg = true;                  // the message is complete: it stays until the next one
            continue;
        }
        if(newMsg)
        {
            rx.clear();
            newMsg = false;
        }
        rx += c;
    }
    if(rx.size() > MAXLEN)
        rx.remove(0, rx.size() - MAXLEN);
    showRx();
}

void FdvPanel::clearRx()
{
    rx.clear();
    newMsg = false;
    showRx();
}

void FdvPanel::showRx()
{
    leRx->setText(rx);
    leRx->setCursorPosition(rx.size());
}
