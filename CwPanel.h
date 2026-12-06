/*
 * CwPanel - the CW messages (macros) panel at the bottom of the panorama (button CWM of the
 * bottom bar). Two rows of 5: [M1][text of M1] .. [M10][text of M10]; the text is edited in
 * place (kept in Options.ini, group CW_Macro, M1 .. M10 - M1 .. M9 as the old CW macro window).
 *   - a click on M<n>: the macro is sent, its button lit while it goes out;
 *   - a click on the lit button: stop.
 * While a macro goes out its field shows the text sent (expanded, upper case) and lights the
 * part already gone out, character by character.
 * The speed and the weight: the keyer of Options -> Keyer (set by the main window). Sending is
 * allowed by the main window (canSend: CW only, the device started), which holds MOX while a
 * macro goes out (txOn / txOff).
 */
#ifndef CWPANEL_H
#define CWPANEL_H

#include <QWidget>
#include <functional>

class QPushButton;
class QLineEdit;
class CwSender;

class CwPanel : public QWidget
{
    Q_OBJECT
public:
    CwPanel(CwSender *sender, QWidget *parent = 0);

    static const int MACROS = 10;
    void loadSettings();
    void sendMacro(int i);
    void stop();

    std::function<QString()> canSend;       // "": may send; else the reason it may not
    std::function<bool()> txOn;             // before a macro: MOX on (false: could not)
    std::function<void()> txOff;            // after it (sent, stopped): MOX off

private slots:
    void onBusy(bool on);
    void onSent(QString item);

private:
    CwSender *snd;
    QPushButton *pb[MACROS];
    QLineEdit *le[MACROS];
    int curMacro;                           // the macro going out, -1: none
    QString sendText;                       // its text as sent
    QString origText;                       // its text as written (back after sending)
    int sentPos;                            // the characters of it gone out
    void showSending(int i, const QString &t);
    void endSending();
    void saveMacro(int i);
    void light(int i);                      // only this button lit (-1: none)
};

#endif // CWPANEL_H
