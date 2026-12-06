/*
 * FdvPanel - the FreeDV free text panel at the bottom of the panorama, one row:
 *   RX: [ the free text received ............ ]  TX: [ the free text sent .............. ]
 *   - shown only with "Free text" on (Options -> Tx/Rx -> FreeDV), in FDV, mode 1600 / 700D /
 *     700E (not RADE); without free text the 8 characters (RADE callsign / the protected
 *     "reliable" text) are sent and the ones received are shown on the S-meter;
 *   - RX: read only, up to 60 characters; cleared when a new reception starts (sync again) and
 *     when a new message starts (after the CR at the end of a message);
 *   - TX: any printable ASCII, up to 60, sent over and over on the text channel; it can be
 *     changed at any time except while transmitting;
 *   - both fields the same width, they follow the width of the window.
 */
#ifndef FDVPANEL_H
#define FDVPANEL_H

#include <QWidget>

class QLineEdit;
class QLabel;

class FdvPanel : public QWidget
{
    Q_OBJECT
public:
    FdvPanel(QWidget *parent = 0);
    void setOn(bool on);
    void setText(const QString &t);         // the TX text (settings)
    QString text() const;
    void addReceived(const QString &s);     // the characters received ('\n': the end of a message)
    void clearRx();                         // a new reception
    void setTx(bool tx);                    // transmitting: the TX field cannot be changed
    void setTextChannel(bool ok);           // false: libfdv without the text channel (old)

signals:
    void textEdited(QString t);

private:
    QLineEdit *leRx, *leTx;
    QString rx;
    bool newMsg = false;
    bool textOk = true;
    bool txNow = false;
    void showRx();
    void updateTx();
};

#endif // FDVPANEL_H
