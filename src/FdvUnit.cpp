// FreeDV digital voice: the libfdv.dll wrapper, see FdvUnit.h
#include "FdvUnit.h"
#include <QLibrary>
#include <QDebug>
#include <cstring>

// the C API of libfdv (fdv_api.h); fdv_status_t is the same as FdvUnit::Status
struct FdvUnit::Api
{
    int   (*version)(void);
    void *(*create)(int mode);
    void  (*destroy)(void *f);
    void  (*setMode)(void *f, int mode);
    void  (*setCallsign)(void *f, const char *cs);
    void  (*rxWrite)(void *f, const float *in, int n);
    int   (*rxRead)(void *f, float *out, int n);
    void  (*txStart)(void *f);
    void  (*txStop)(void *f);
    void  (*txWrite)(void *f, const float *mic, int n);
    int   (*txRead)(void *f, float *out, int n);
    void  (*status)(void *f, Status *st);
    void  (*setText)(void *f, const char *t);           // 1.10 on (0: none)
    void  (*setTextMode)(void *f, int reliableCallsign);
    int   (*readText)(void *f, char *buf, int size);
};

// the decoded speech (FARGAN / codec2, about -18 dBFS rms) to the level of the receiver audio
static const float RX_SPEECH_GAIN = 2.0f;

FdvUnit::FdvUnit()
    : api(0), obj(0), curMode(RADE), rxOn(false), txActiveFlag(false)
{
}

FdvUnit::~FdvUnit()
{
    rxOn = false;
    txActiveFlag = false;
    if(api && obj)
        api->destroy(obj);
    delete api;
}

const char *FdvUnit::modeName(int m)
{
    static const char *n[MODES] = { "RADE", "1600", "700D", "700E" };
    return (m >= 0 && m < MODES) ? n[m] : "?";
}

bool FdvUnit::load()
{
    if(obj)
        return true;
    if(!err.isEmpty())
        return false;                       // tried already
    QLibrary *lib = new QLibrary("libfdv");
    if(!lib->load())
    {
        err = "libfdv.dll not loaded: " + lib->errorString();
        qWarning() << "FreeDV:" << err;
        return false;
    }
    Api *a = new Api;
    bool ok = true;
    auto r = [&](const char *name) {
        QFunctionPointer f = lib->resolve(name);
        if(!f)
        {
            ok = false;
            qWarning() << "FreeDV: no" << name;
        }
        return f;
    };
    a->version = (decltype(a->version))r("fdv_version");
    a->create = (decltype(a->create))r("fdv_create");
    a->destroy = (decltype(a->destroy))r("fdv_destroy");
    a->setMode = (decltype(a->setMode))r("fdv_set_mode");
    a->setCallsign = (decltype(a->setCallsign))r("fdv_set_callsign");
    a->rxWrite = (decltype(a->rxWrite))r("fdv_rx_write");
    a->rxRead = (decltype(a->rxRead))r("fdv_rx_read");
    a->txStart = (decltype(a->txStart))r("fdv_tx_start");
    a->txStop = (decltype(a->txStop))r("fdv_tx_stop");
    a->txWrite = (decltype(a->txWrite))r("fdv_tx_write");
    a->txRead = (decltype(a->txRead))r("fdv_tx_read");
    a->status = (decltype(a->status))r("fdv_status");
    if(!ok)
    {
        err = "libfdv.dll: not the MicronSDR build";
        delete a;
        return false;
    }
    a->setText = (decltype(a->setText))lib->resolve("fdv_set_text");        // optional (1.10)
    a->readText = (decltype(a->readText))lib->resolve("fdv_read_text");
    a->setTextMode = (decltype(a->setTextMode))lib->resolve("fdv_set_text_mode");
    if(!a->setText || !a->readText)
        a->setText = 0, a->readText = 0;
    api = a;
    obj = api->create(curMode);
    api->setCallsign(obj, callsign.toLatin1().constData());
    if(api->setText)
        api->setText(obj, text.toLatin1().constData());
    if(api->setTextMode)
        api->setTextMode(obj, textCall ? 1 : 0);
    qDebug() << "FreeDV: libfdv" << api->version() << "loaded, mode" << modeName(curMode);
    return true;
}

void FdvUnit::setMode(int m)
{
    curMode = qBound(0, m, MODES - 1);
    if(obj)
        api->setMode(obj, curMode);
}

void FdvUnit::setCallsign(const QString &cs)
{
    callsign = cs.trimmed().toUpper().left(8);
    if(obj)
        api->setCallsign(obj, callsign.toLatin1().constData());
}

void FdvUnit::setText(const QString &t)
{
    text.clear();
    for(QChar c : t)
        if(c.unicode() >= 32 && c.unicode() <= 126 && text.size() < 60)
            text += c;                      // printable ASCII only
    if(obj && api->setText)
        api->setText(obj, text.toLatin1().constData());
}

void FdvUnit::setTextMode(bool callsign)
{
    textCall = callsign;
    if(obj && api->setTextMode)
        api->setTextMode(obj, callsign ? 1 : 0);
}

QString FdvUnit::readText()
{
    if(!obj || !api->readText)
        return QString();
    char buf[1024];
    const int n = api->readText(obj, buf, sizeof buf);
    return n > 0 ? QString::fromLatin1(buf, n) : QString();
}

bool FdvUnit::hasText() const
{
    return api && api->readText;
}

void FdvUnit::rx(float *l, float *r, unsigned long n)
{
    if(!rxOn.load(std::memory_order_acquire) || n > 16384)
        return;
    static float mono[16384];
    for(unsigned long i = 0; i < n; i++)
        mono[i] = 0.5f * (l[i] + r[i]);
    api->rxWrite(obj, mono, (int)n);
    api->rxRead(obj, mono, (int)n);
    for(unsigned long i = 0; i < n; i++)
        l[i] = r[i] = mono[i] * RX_SPEECH_GAIN;
}

void FdvUnit::txStart()
{
    if(!obj)
        return;
    api->txStart(obj);
    txActiveFlag.store(true, std::memory_order_release);
}

void FdvUnit::txStop()
{
    if(obj)
        api->txStop(obj);
}

void FdvUnit::tx(float *l, float *r, unsigned long n)
{
    if(!txActiveFlag.load(std::memory_order_acquire))
        return;
    api->txWrite(obj, l, (int)n);
    api->txRead(obj, l, (int)n);
    std::memcpy(r, l, sizeof(float) * n);
}

bool FdvUnit::status(Status *st)
{
    if(!obj)
        return false;
    api->status(obj, st);
    if(!st->txActive)
        txActiveFlag.store(false, std::memory_order_release);
    return true;
}
