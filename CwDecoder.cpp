// CW decoder thread: see CwDecoder.h
#include "CwDecoder.h"
#include "CwDecCore.h"
#include <QCoreApplication>
#include <QLibrary>
#include <QDebug>

CwDecoder::CwDecoder(QObject *parent)
    : QThread(parent), active(false), quit(false), resetReq(false), pitchSet(-1.0f), sqlSet(10.0f), cwPitchSet(600.0f), typeSet(0),
      ring(1 << 16), mask((1 << 16) - 1), wr(0), rd(0)
{
    start(QThread::LowPriority);
}

CwDecoder::~CwDecoder()
{
    quit.store(true);
    wait(2000);
}

void CwDecoder::setActive(bool on)
{
    if(on && !active.load())
    {
        rd.store(wr.load());
        resetReq.store(true);
    }
    active.store(on);
}

void CwDecoder::audio(const float *x, unsigned long n)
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

void CwDecoder::run()
{
    CwDecCore core;
    std::vector<float> chunk;
    int tick = 0;
    QLibrary ort;
    bool deepTried = false;
    QString lastProv;
    while(!quit.load())
    {
        msleep(40);
        if(!active.load())
            continue;
        int t = typeSet.load();
        if(t == CwDecCore::DEEP && !core.deepReady())
        {
            // DeepCW: onnxruntime.dll and the model next to the program, loaded the first time
            QString err;
            if(!deepTried)
            {
                deepTried = true;
                const QString dir = QCoreApplication::applicationDirPath();
                ort.setFileName(dir + "/onnxruntime");
                void *fn = ort.load() ? (void *)ort.resolve("OrtGetApiBase") : 0;
                std::string e;
                if(!fn)
                    err = "onnxruntime.dll: " + ort.errorString();
                else if(!core.initDeep(fn, (dir + "/model.onnx").toUtf8().toStdString(),
                                       (dir + "/model.onnx.json").toUtf8().toStdString(), e))
                    err = QString::fromStdString(e);
                if(err.isEmpty())
                    qDebug() << "CW decoder: DeepCW loaded";
            }
            else
                err = "DeepCW could not be started (see the log)";
            if(!core.deepReady())
            {
                qWarning() << "CW decoder: DeepCW:" << err;
                typeSet.store(CwDecCore::GGM);
                emit typeError(CwDecCore::DEEP, err);
                t = CwDecCore::GGM;
            }
        }
        core.setType(t);
        core.setCwPitch(cwPitchSet.load());
        if(resetReq.exchange(false))
            core.reset();
        core.setPitch(pitchSet.load());
        core.setSquelch(sqlSet.load());
        const size_t r = rd.load(std::memory_order_relaxed);
        const size_t n = wr.load(std::memory_order_acquire) - r;
        if(n == 0)
            continue;
        chunk.resize(n);
        for(size_t i = 0; i < n; i++)
            chunk[i] = ring[(r + i) & mask];
        rd.store(r + n, std::memory_order_release);
        std::string s = core.process(chunk.data(), (int)n);
        if(!s.empty())
        {
            QString txt;
            for(char c : s)
                txt += (c == '\n' || c == '\r') ? QChar(' ') : QChar::fromLatin1(c);
            emit text(txt);
        }
        const QString pv = QString::fromLatin1(core.provisional().c_str());
        if(pv != lastProv)
        {
            lastProv = pv;
            emit provisional(pv);
        }
        if(++tick >= 6)                 // the state about 4 times a second
        {
            tick = 0;
            emit state(core.pitch(), core.wpm(), core.contrastDb(), core.open());
        }
    }
}
