// RTTY decoder thread: see RttyDecoder.h
#include "RttyDecoder.h"
#include "DeepRttyDecoder.h"
#include <QCoreApplication>
#include <QLibrary>
#include <QDebug>
#include <cmath>

RttyDecoder::RttyDecoder(QObject *parent)
    : QThread(parent), active(false), quit(false), resetReq(false), invertSet(false), usosSet(true),
      centreSet(2210.0f), ring(1 << 17), mask((1 << 17) - 1), wr(0), rd(0)
{
    start(QThread::LowPriority);
}

RttyDecoder::~RttyDecoder()
{
    quit.store(true);
    wait(3000);
}

void RttyDecoder::setActive(bool on)
{
    if(on && !active.load())
    {
        rd.store(wr.load());
        resetReq.store(true);
    }
    active.store(on);
}

void RttyDecoder::audio(const float *x, unsigned long n)
{
    if(!active.load(std::memory_order_relaxed))
        return;
    size_t w = wr.load(std::memory_order_relaxed);
    if(w - rd.load(std::memory_order_acquire) + n > ring.size())
        return;                         // the thread is behind: this block is lost
    for(unsigned long i = 0; i < n; i++)
        ring[(w + i) & mask] = x[i];
    wr.store(w + n, std::memory_order_release);
}

void RttyDecoder::run()
{
    DeepRttyDecoder dec;
    std::vector<float> chunk;
    int tick = 0;
    QLibrary ort;
    bool tried = false;
    QString lastProv;
    float centreSeen = -1.0f;
    while(!quit.load())
    {
        msleep(40);
        if(!active.load())
            continue;
        if(!dec.ready())
        {
            if(tried)
            {
                rd.store(wr.load());    // nothing to do with the audio
                continue;
            }
            // onnxruntime.dll and the model next to the program, loaded the first time
            tried = true;
            const QString dir = QCoreApplication::applicationDirPath();
            ort.setFileName(dir + "/onnxruntime");
            void *fn = ort.load() ? (void *)ort.resolve("OrtGetApiBase") : 0;
            std::string e;
            QString err;
            if(!fn)
                err = "onnxruntime.dll: " + ort.errorString();
            else if(!dec.init((DeepRttyDecoder::GetApiBaseFn)fn, (dir + "/deeprtty.onnx").toUtf8().toStdString(),
                              (dir + "/deeprtty.onnx.json").toUtf8().toStdString(), e))
                err = QString::fromStdString(e);
            if(!err.isEmpty())
            {
                qWarning() << "RTTY decoder: DeepRTTY:" << err;
                emit error(err);
                continue;
            }
            qDebug() << "RTTY decoder: DeepRTTY loaded";
        }
        if(resetReq.exchange(false))
        {
            dec.reset();
            lastProv.clear();
            emit provisional(QString());
        }
        dec.setInvert(invertSet.load());
        dec.setUsos(usosSet.load());
        // the centre: taken when it is set
        const float c = centreSet.load();
        if(c != centreSeen)
        {
            centreSeen = c;
            dec.setCentre(c);
        }
        const size_t r = rd.load(std::memory_order_relaxed);
        const size_t n = wr.load(std::memory_order_acquire) - r;
        if(n == 0)
            continue;
        chunk.resize(n);
        for(size_t i = 0; i < n; i++)
            chunk[i] = ring[(r + i) & mask];
        rd.store(r + n, std::memory_order_release);
        const std::string s = dec.process(chunk.data(), (int)n);
        if(!s.empty())
            emit text(QString::fromLatin1(s.c_str()));
        const QString pv = QString::fromLatin1(dec.provisional().c_str());
        if(pv != lastProv)
        {
            lastProv = pv;
            emit provisional(pv);
        }
        if(++tick >= 6)                 // the state about 4 times a second
        {
            tick = 0;
            emit state((float)dec.centre(), dec.levelDb());
        }
    }
}
