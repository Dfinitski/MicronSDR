/*
 * CwSender - sends text in Morse code with the CW key of the PC (Micron-TRX: UCP byte 47).
 * The device keys the transmitter itself in CW (UCP byte 46 = 1: TX delay, hang time, side
 * tone); this class only times the key: its own thread, about 1 ms accurate.
 *
 * The key goes out through keyFn (set by the main window: it allows the key only in CW). The
 * Morse table is the one of the old ExpertSDR keyer (CW/CwCore.cpp), plus the usual
 * punctuation; <AR>, <SK>, <BT>, <KN> ... - the letters inside < > without the letter space
 * (prosigns). Unknown characters are skipped.
 *
 * Timing (PARIS): unit = 1200 / WPM ms; dot 1, dash 3, element space 1, letter space 3, word
 * space 7 units. The weight (33 .. 66, 50 = standard) lengthens the key-down times by
 * (weight - 50) / 50 of a unit and shortens the spaces after them by the same, so the speed
 * stays.
 */
#ifndef CWSENDER_H
#define CWSENDER_H

#include <QThread>
#include <QMutex>
#include <QWaitCondition>
#include <QString>
#include <atomic>
#include <functional>

class CwSender : public QThread
{
    Q_OBJECT
public:
    CwSender(QObject *parent = 0);
    ~CwSender();

    std::function<void(bool)> keyFn;        // the key (any thread: called from this one)

    void send(const QString &text);         // appended to what is still to send
    void abort();                           // stop now, the key up
    bool busy() const { return isBusy.load(); }
    void setSpeed(int wpm) { wpmNow.store(qBound(5, wpm, 60)); }
    void setWeight(int w) { weightNow.store(qBound(33, w, 66)); }
    int  speed() const { return wpmNow.load(); }

    // The remote mode (micron-server): the text goes to the server, which keys the transmitter
    // with its own timer (the key over the network would not keep the timing); its busy state
    // comes back with setRemoteBusy. Unset: the key of this computer as always.
    std::function<void(const QString &text, int wpm)> remoteSend;
    std::function<void()> remoteAbort;
    void setRemoteBusy(bool on);

    static QString morse(QChar c);          // ".-" etc., empty: unknown

signals:
    void busyChanged(bool on);
    void sent(QString text);                // a character (or prosign) has gone out

protected:
    void run() override;

private:
    QMutex mtx;
    QWaitCondition cond;
    QString queue;
    std::atomic<bool> quit, isBusy;
    std::atomic<int> gen;                   // +1 by abort(): the element going out stops
    int genNow;                             // the thread: gen of the current character
    std::atomic<int> wpmNow, weightNow;
    bool waitMs(double ms);                 // false: aborted
    void key(bool on);
};

#endif // CWSENDER_H
