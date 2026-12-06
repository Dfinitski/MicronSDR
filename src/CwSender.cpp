// Morse code with the CW key of the PC: see CwSender.h
#include "CwSender.h"
#include <QElapsedTimer>
#include <QHash>
#include <QDebug>
#ifdef Q_OS_WIN
#include <windows.h>
#include <mmsystem.h>
#endif

CwSender::CwSender(QObject *parent)
    : QThread(parent), quit(false), isBusy(false), gen(0), genNow(0), wpmNow(20), weightNow(50)
{
    start(QThread::TimeCriticalPriority);
}

CwSender::~CwSender()
{
    quit.store(true);
    gen.fetch_add(1);
    {
        QMutexLocker l(&mtx);
        cond.wakeAll();
    }
    wait(2000);
}

QString CwSender::morse(QChar c)
{
    static QHash<QChar, QString> t;
    if(t.isEmpty())
    {
        const char *tab[][2] = {
            { "A", ".-" }, { "B", "-..." }, { "C", "-.-." }, { "D", "-.." }, { "E", "." },
            { "F", "..-." }, { "G", "--." }, { "H", "...." }, { "I", ".." }, { "J", ".---" },
            { "K", "-.-" }, { "L", ".-.." }, { "M", "--" }, { "N", "-." }, { "O", "---" },
            { "P", ".--." }, { "Q", "--.-" }, { "R", ".-." }, { "S", "..." }, { "T", "-" },
            { "U", "..-" }, { "V", "...-" }, { "W", ".--" }, { "X", "-..-" }, { "Y", "-.--" },
            { "Z", "--.." },
            { "0", "-----" }, { "1", ".----" }, { "2", "..---" }, { "3", "...--" }, { "4", "....-" },
            { "5", "....." }, { "6", "-...." }, { "7", "--..." }, { "8", "---.." }, { "9", "----." },
            { "?", "..--.." }, { "/", "-..-." }, { "=", "-...-" }, { ".", ".-.-.-" }, { ",", "--..--" },
            { "+", ".-.-." }, { "-", "-....-" }, { ":", "---..." }, { ";", "-.-.-." }, { "(", "-.--." },
            { ")", "-.--.-" }, { "'", ".----." }, { "\"", ".-..-." }, { "@", ".--.-." }, { "!", "-.-.--" },
            { "&", ".-..." }, { "_", "..--.-" }, { "$", "...-..-" }
        };
        for(auto &e : tab)
            t.insert(QChar(e[0][0]), QString::fromLatin1(e[1]));
    }
    return t.value(c.toUpper());
}

void CwSender::setRemoteBusy(bool on)
{
    if(isBusy.exchange(on) != on)
        emit busyChanged(on);
}

void CwSender::send(const QString &text)
{
    if(remoteSend)
    {
        remoteSend(text, wpmNow.load());
        if(!isBusy.exchange(true))
            emit busyChanged(true);     // at once: the server's "busy" comes a little later
        return;
    }
    QMutexLocker l(&mtx);
    queue += text;
    cond.wakeAll();
}

void CwSender::abort()
{
    if(remoteAbort)
        remoteAbort();
    QMutexLocker l(&mtx);
    queue.clear();
    gen.fetch_add(1);
    cond.wakeAll();
}

void CwSender::key(bool on)
{
    if(keyFn)
        keyFn(on);
}

// waits until ms from now (sleeps, the last 2 ms spinning: about 0.1 ms accurate)
bool CwSender::waitMs(double ms)
{
    QElapsedTimer t;
    t.start();
    const qint64 end = (qint64)(ms * 1e6);
    for(;;)
    {
        if(gen.load() != genNow || quit.load())
            return false;
        const qint64 left = end - t.nsecsElapsed();
        if(left <= 0)
            return true;
        if(left > 3000000)
            QThread::msleep((unsigned long)((left - 2000000) / 1000000));
        else
            QThread::yieldCurrentThread();
    }
}

void CwSender::run()
{
#ifdef Q_OS_WIN
    timeBeginPeriod(1);             // 1 ms sleeps
#endif
    while(!quit.load())
    {
        QString item;
        {
            QMutexLocker l(&mtx);
            while(queue.isEmpty() && !quit.load())
            {
                if(isBusy.load())
                {
                    isBusy.store(false);
                    emit busyChanged(false);
                }
                cond.wait(&mtx);
            }
            if(quit.load())
                break;
            genNow = gen.load();
            // one character, or a prosign <..>
            if(queue.at(0) == '<' && queue.indexOf('>') > 0)
            {
                const int e = queue.indexOf('>');
                item = queue.mid(0, e + 1);
                queue.remove(0, e + 1);
            }
            else
            {
                item = queue.left(1);
                queue.remove(0, 1);
            }
        }
        if(!isBusy.load())
        {
            isBusy.store(true);
            emit busyChanged(true);
        }
        const double unit = 1200.0 / wpmNow.load();
        const double extra = unit * (weightNow.load() - 50) / 50.0;
        bool ok = true;
        if(item.at(0).isSpace())
        {
            // word space: 7 units, 3 of them already after the last letter
            ok = waitMs(4.0 * unit);
        }
        else
        {
            QString code;
            const QString letters = (item.size() > 1) ? item.mid(1, item.size() - 2) : item;
            for(QChar c : letters)
                code += morse(c);
            for(int i = 0; i < code.size() && ok; i++)
            {
                key(true);
                ok = waitMs((code.at(i) == '-' ? 3.0 : 1.0) * unit + extra);
                key(false);
                if(ok)
                    ok = waitMs((i + 1 < code.size() ? 1.0 : 3.0) * unit - extra);
            }
            if(ok && !code.isEmpty())
                emit sent(item);
        }
        if(!ok)
            key(false);             // aborted (the queue: emptied by abort, or a new text)
    }
    key(false);
#ifdef Q_OS_WIN
    timeEndPeriod(1);
#endif
}
