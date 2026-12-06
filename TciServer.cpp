// TCI server: see TciServer.h
#include "TciServer.h"
#include "micronsdr.h"
#include "ui_micronsdr.h"
#include "Options.h"
#include <QCryptographicHash>
#include <QHostAddress>
#include <QSettings>
#include <QDir>
#include <QDateTime>
#include <QDebug>
#include <cmath>
#include <cstring>

// ---- rings and the rate change -----------------------------------------------------------------

TciRing::TciRing(int log2size)
    : buf((size_t)1 << log2size), mask(((size_t)1 << log2size) - 1), wr(0), rd(0)
{
}

int TciRing::write(const float *d, int n)
{
    const size_t w = wr.load(std::memory_order_relaxed);
    const size_t r = rd.load(std::memory_order_acquire);
    const size_t space = buf.size() - (w - r);
    if((size_t)n > space)
        n = (int)space;
    for(int i = 0; i < n; i++)
        buf[(w + i) & mask] = d[i];
    wr.store(w + n, std::memory_order_release);
    return n;
}

int TciRing::read(float *d, int n)
{
    const size_t r = rd.load(std::memory_order_relaxed);
    const size_t w = wr.load(std::memory_order_acquire);
    if((size_t)n > w - r)
        n = (int)(w - r);
    for(int i = 0; i < n; i++)
        d[i] = buf[(r + i) & mask];
    rd.store(r + n, std::memory_order_release);
    return n;
}

int TciRing::avail() const
{
    return (int)(wr.load(std::memory_order_acquire) - rd.load(std::memory_order_acquire));
}

void TciRing::reset()
{
    rd.store(wr.load(std::memory_order_acquire), std::memory_order_release);
}

void TciRate::setFactor(int factor)
{
    factor = qBound(1, factor, 12);
    if(factor == f && !h.empty())
        return;
    f = factor;
    // windowed sinc (Blackman), the passband to 0.45 of the low rate
    const int taps = (f == 1) ? 1 : 24 * f + 1;
    h.assign(taps, 0.0f);
    if(f == 1)
        h[0] = 1.0f;
    else
    {
        const double fc = 0.45 / f;             // cycles per sample at 48 kHz
        double sum = 0.0;
        for(int i = 0; i < taps; i++)
        {
            const double m = i - (taps - 1) / 2.0;
            const double s = (m == 0.0) ? 2.0 * fc : sin(2.0 * M_PI * fc * m) / (M_PI * m);
            const double w = 0.42 - 0.5 * cos(2.0 * M_PI * i / (taps - 1)) + 0.08 * cos(4.0 * M_PI * i / (taps - 1));
            h[i] = (float)(s * w);
            sum += s * w;
        }
        for(int i = 0; i < taps; i++)
            h[i] = (float)(h[i] / sum);
    }
    reset();
}

void TciRate::reset()
{
    hist.assign(h.size() * 2, 0.0f);
    pos = 0;
    phase = 0;
}

int TciRate::decimate(const float *in, int n, float *out)
{
    if(f == 1)
    {
        memcpy(out, in, sizeof(float) * n);
        return n;
    }
    const int taps = (int)h.size();
    int k = 0;
    for(int i = 0; i < n; i++)
    {
        // the history twice: hist[pos .. pos + taps - 1] is the last taps samples, oldest first
        hist[pos] = hist[pos + taps] = in[i];
        pos = (pos + 1) % taps;
        if(++phase >= f)
        {
            phase = 0;
            const float *x = &hist[pos];
            float y = 0.0f;
            for(int j = 0; j < taps; j++)
                y += h[j] * x[j];
            out[k++] = y;
        }
    }
    return k;
}

int TciRate::interpolate(const float *in, int n, float *out)
{
    if(f == 1)
    {
        memcpy(out, in, sizeof(float) * n);
        return n;
    }
    // zero stuffing by f and the low pass (gain f): polyphase, the history of the input samples
    const int taps = (int)h.size();
    const int len = (taps + f - 1) / f;         // input samples under the filter
    if((int)hist.size() != 2 * len)
    {
        hist.assign(2 * len, 0.0f);
        pos = 0;
    }
    int k = 0;
    for(int i = 0; i < n; i++)
    {
        hist[pos] = hist[pos + len] = in[i];
        pos = (pos + 1) % len;
        const float *x = &hist[pos];            // oldest first, x[len - 1] = in[i]
        for(int p = 0; p < f; p++)
        {
            float y = 0.0f;
            for(int j = 0; j < len; j++)
            {
                const int t = j * f + p;
                if(t < taps)
                    y += h[t] * x[len - 1 - j];
            }
            out[k++] = y * f;
        }
    }
    return k;
}

// ---- a client --------------------------------------------------------------------------------------

struct TciClient
{
    QTcpSocket *sock;
    QByteArray in;              // received, not used yet
    bool ws;                    // the WebSocket handshake is done
    QByteArray frag;            // a fragmented message
    int fragOp;
    // streams
    bool audioOn, iqOn;
    int  audioRate;             // 48000 / 24000 / 16000 / 12000 / 8000
    int  sampleType;            // 0 int16, 1 int24, 2 int32, 3 float32
    int  channels;              // 1 / 2
    int  samples;               // samples (per channel) in a packet
    int  txBufMs;
    bool modernTx;              // audio_stream_* sent: TX_CHRONO length = samples x channels
    TciRate decL, decR;
    std::vector<float> pend;    // the audio at the client rate, interleaved stereo
    bool rxSens, txSens;
    int  rxSensMs, txSensMs;
    qint64 rxSensNext, txSensNext;

    TciClient(QTcpSocket *s)
        : sock(s), ws(false), fragOp(0), audioOn(false), iqOn(false), audioRate(48000), sampleType(3),
          channels(2), samples(2048), txBufMs(50), modernTx(false), rxSens(false), txSens(false),
          rxSensMs(200), txSensMs(200), rxSensNext(0), txSensNext(0)
    {
        decL.setFactor(1);
        decR.setFactor(1);
    }
};

enum { ST_IQ = 0, ST_RX_AUDIO = 1, ST_TX_AUDIO = 2, ST_TX_CHRONO = 3 };
enum { FMT_INT16 = 0, FMT_INT24 = 1, FMT_INT32 = 2, FMT_FLOAT32 = 3 };

static QString b2s(bool b) { return b ? "true" : "false"; }
static bool s2b(const QString &s) { QString t = s.trimmed().toLower(); return t == "true" || t == "1" || t == "on"; }
static int gainToDb(int v, int full) { return v <= 0 ? -60 : qMax(-60, (int)lround(20.0 * log10((double)v / full))); }
static int dbToGain(double db, int full) { return db <= -60.0 ? 0 : qBound(0, (int)lround(full * pow(10.0, db / 20.0)), full); }

// ---- the server ---------------------------------------------------------------------------------------

TciServer::TciServer(MicronSDR *s, Options *o, QObject *parent)
    : QObject(parent), sdr(s), opt(o), server(new QTcpServer(this)), loading(false),
      wantAudio(false), wantIq(false), txActive(false), swapIq(false),
      rxRing(17), iqRing(17), txRing(16), txOwner(0), txUpRate(0), chronoOut(0), chronoLastMs(0),
      txByTci(false), rxDbm(-140.0f)
{
    lastMsgMs = 0;
    iqUpI.setFactor(2);
    iqUpQ.setFactor(2);
    last.valid = false;
    clock.start();
    stateTimer = new QTimer(this);
    streamTimer = new QTimer(this);
    streamTimer->setInterval(10);
    streamTimer->setTimerType(Qt::PreciseTimer);
    connect(stateTimer, &QTimer::timeout, this, &TciServer::onStateTimer);
    connect(streamTimer, &QTimer::timeout, this, &TciServer::onStreamTimer);
    connect(server, &QTcpServer::newConnection, this, &TciServer::onNewConnection);

    connect(opt->chbTciEnable, &QCheckBox::toggled, this, &TciServer::onEnable);
    connect(opt->sbTciRate, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int ms) {
        stateTimer->setInterval(ms);
        saveSettings();
    });
    connect(opt->chbTciSwapIq, &QCheckBox::toggled, this, [this](bool on) {
        swapIq.store(on);
        saveSettings();
    });
    for(QCheckBox *c : { opt->chbTciEmuProto, opt->chbTciEmuDev, opt->chbTciInitState, opt->chbTciCwAuto,
                         opt->chbTciCwOut, opt->chbTciLog, opt->chbTciIq96 })
        connect(c, &QCheckBox::toggled, this, [this]() { saveSettings(); });
    connect(opt->chbTciCwOut, &QCheckBox::toggled, this, [this]() { last.valid = false; });
    connect(opt->cbTciTxCh, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() { saveSettings(); });
    connect(opt->sbTciPort, QOverload<int>::of(&QSpinBox::valueChanged), this, [this]() { saveSettings(); });
    connect(opt->cbTciAddr, &QComboBox::editTextChanged, this, [this]() { saveSettings(); });
    updateStatus();
}

TciServer::~TciServer()
{
    txActive.store(false);
    stopServer();
}

void TciServer::loadSettings()
{
    loading = true;
    QSettings st(QDir::homePath() + "/MicronSDR/Options.ini", QSettings::IniFormat);
    st.beginGroup("TCI");
    opt->cbTciAddr->setEditText(st.value("Address", "127.0.0.1").toString());
    opt->sbTciPort->setValue(st.value("Port", 40001).toInt());
    opt->chbTciEmuProto->setChecked(st.value("ProtocolExpertSDR3", true).toBool());
    opt->chbTciEmuDev->setChecked(st.value("DeviceSunSDR2PRO", false).toBool());
    opt->chbTciInitState->setChecked(st.value("InitialState", true).toBool());
    opt->chbTciCwOut->setChecked(st.value("CwOut", true).toBool());
    opt->chbTciCwAuto->setChecked(st.value("CwAuto", true).toBool());
    opt->chbTciSwapIq->setChecked(st.value("SwapIq", false).toBool());
    opt->chbTciIq96->setChecked(st.value("Iq96", true).toBool());
    opt->chbTciLog->setChecked(st.value("Log", false).toBool());
    opt->sbTciRate->setValue(st.value("RateMs", 50).toInt());
    opt->cbTciTxCh->setCurrentIndex(qBound(0, st.value("TxChannel", 0).toInt(), 2));
    const bool en = st.value("Enabled", false).toBool();
    st.endGroup();
    swapIq.store(opt->chbTciSwapIq->isChecked());
    stateTimer->setInterval(opt->sbTciRate->value());
    loading = false;
    opt->chbTciEnable->setChecked(en);          // -> onEnable
    if(en && !server->isListening())
        startServer();
}

void TciServer::saveSettings()
{
    if(loading)
        return;
    QSettings st(QDir::homePath() + "/MicronSDR/Options.ini", QSettings::IniFormat);
    st.beginGroup("TCI");
    st.setValue("Enabled", opt->chbTciEnable->isChecked());
    st.setValue("Address", opt->cbTciAddr->currentText().trimmed());
    st.setValue("Port", opt->sbTciPort->value());
    st.setValue("ProtocolExpertSDR3", opt->chbTciEmuProto->isChecked());
    st.setValue("DeviceSunSDR2PRO", opt->chbTciEmuDev->isChecked());
    st.setValue("InitialState", opt->chbTciInitState->isChecked());
    st.setValue("CwOut", opt->chbTciCwOut->isChecked());
    st.setValue("CwAuto", opt->chbTciCwAuto->isChecked());
    st.setValue("SwapIq", opt->chbTciSwapIq->isChecked());
    st.setValue("Iq96", opt->chbTciIq96->isChecked());
    st.setValue("Log", opt->chbTciLog->isChecked());
    st.setValue("RateMs", opt->sbTciRate->value());
    st.setValue("TxChannel", opt->cbTciTxCh->currentIndex());
    st.endGroup();
}

void TciServer::onEnable(bool on)
{
    if(loading)
        return;
    saveSettings();
    if(on)
        startServer();
    else
        stopServer();
}

void TciServer::startServer()
{
    stopServer();
    QString a = opt->cbTciAddr->currentText().trimmed();
    QHostAddress addr;
    if(a.isEmpty() || a == "0.0.0.0" || a == "*")
        addr = QHostAddress::AnyIPv4;
    else if(!addr.setAddress(a))
    {
        updateStatus("bad address " + a);
        return;
    }
    if(!server->listen(addr, (quint16)opt->sbTciPort->value()))
    {
        updateStatus(server->errorString());
        qWarning() << "TCI: listen" << a << opt->sbTciPort->value() << "failed:" << server->errorString();
        return;
    }
    qDebug() << "TCI: listening on" << addr.toString() << server->serverPort();
    last.valid = false;
    stateTimer->start(opt->sbTciRate->value());
    streamTimer->start();
    updateStatus();
}

void TciServer::stopServer()
{
    while(!clients.isEmpty())
        closeClient(clients.first());
    if(server->isListening())
    {
        server->close();
        qDebug() << "TCI: stopped";
    }
    stateTimer->stop();
    streamTimer->stop();
    updateStatus();
}

void TciServer::updateStatus(const QString &err)
{
    QString s;
    if(!err.isEmpty())
        s = "<font color=#FF6060>Error: " + err.toHtmlEscaped() + "</font>";
    else if(server->isListening())
        s = QString("Running, %1 client%2").arg(clients.size()).arg(clients.size() == 1 ? "" : "s");
    else
        s = "Stopped";
    opt->lbTciStatus->setText(s);
    opt->lbTciStatus->setToolTip(err);
}

void TciServer::log(bool in, const QString &s)
{
    if(!opt->chbTciLog->isChecked())
        return;
    opt->pteTciLog->appendPlainText(QTime::currentTime().toString("HH:mm:ss.zzz ") + (in ? "< " : "> ") + s);
}

// ---- connections, WebSocket ------------------------------------------------------------------------------

void TciServer::onNewConnection()
{
    while(server->hasPendingConnections())
    {
        QTcpSocket *s = server->nextPendingConnection();
        s->setSocketOption(QAbstractSocket::LowDelayOption, 1);
        TciClient *c = new TciClient(s);
        clients.append(c);
        connect(s, &QTcpSocket::readyRead, this, &TciServer::onReadyRead);
        connect(s, &QTcpSocket::disconnected, this, &TciServer::onDisconnected);
        qDebug() << "TCI: client" << s->peerAddress().toString() << s->peerPort();
        log(true, "connect " + s->peerAddress().toString());
        updateStatus();
    }
}

void TciServer::onDisconnected()
{
    QTcpSocket *s = qobject_cast<QTcpSocket *>(sender());
    for(TciClient *c : clients)
        if(c->sock == s)
        {
            closeClient(c);
            break;
        }
}

void TciServer::closeClient(TciClient *c)
{
    if(!clients.contains(c))
        return;
    clients.removeAll(c);
    if(c == txOwner || (txByTci && clients.isEmpty()))
        txRelease();                // the client that transmits is gone: back to receive
    log(true, "disconnect " + c->sock->peerAddress().toString());
    c->sock->disconnect(this);
    c->sock->abort();
    c->sock->deleteLater();
    delete c;
    updateWants();
    updateStatus();
}

void TciServer::onReadyRead()
{
    QTcpSocket *s = qobject_cast<QTcpSocket *>(sender());
    TciClient *c = 0;
    for(TciClient *x : clients)
        if(x->sock == s)
            c = x;
    if(!c)
        return;
    c->in += s->readAll();
    if(!c->ws)
        handshake(c);
    if(c->ws && clients.contains(c))
        parseFrames(c);
}

void TciServer::handshake(TciClient *c)
{
    const int end = c->in.indexOf("\r\n\r\n");
    if(end < 0)
    {
        if(c->in.size() > 16384)
            closeClient(c);
        return;
    }
    const QList<QByteArray> lines = c->in.left(end).split('\n');
    c->in.remove(0, end + 4);
    QByteArray key;
    for(const QByteArray &l : lines)
    {
        const int p = l.indexOf(':');
        if(p > 0 && l.left(p).trimmed().toLower() == "sec-websocket-key")
            key = l.mid(p + 1).trimmed();
    }
    if(key.isEmpty())
    {
        c->sock->write("HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\n\r\n");
        c->sock->flush();
        closeClient(c);
        return;
    }
    const QByteArray accept = QCryptographicHash::hash(key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11",
                                                       QCryptographicHash::Sha1).toBase64();
    c->sock->write("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                   "Sec-WebSocket-Accept: " + accept + "\r\n\r\n");
    c->ws = true;
    sendInit(c);
}

void TciServer::parseFrames(TciClient *c)
{
    for(;;)
    {
        const QByteArray &b = c->in;
        if(b.size() < 2)
            return;
        const unsigned char b0 = (unsigned char)b[0], b1 = (unsigned char)b[1];
        const bool fin = b0 & 0x80;
        const int op = b0 & 0x0F;
        const bool masked = b1 & 0x80;
        quint64 len = b1 & 0x7F;
        int hdr = 2;
        if(len == 126)
        {
            if(b.size() < 4)
                return;
            len = ((quint64)(unsigned char)b[2] << 8) | (unsigned char)b[3];
            hdr = 4;
        }
        else if(len == 127)
        {
            if(b.size() < 10)
                return;
            len = 0;
            for(int i = 0; i < 8; i++)
                len = (len << 8) | (unsigned char)b[2 + i];
            hdr = 10;
        }
        if(len > 16 * 1024 * 1024)
        {
            closeClient(c);
            return;
        }
        const int mk = masked ? 4 : 0;
        if((quint64)b.size() < hdr + mk + len)
            return;
        QByteArray payload = b.mid(hdr + mk, (int)len);
        if(masked)
        {
            const char *m = b.constData() + hdr;
            for(int i = 0; i < payload.size(); i++)
                payload[i] = payload[i] ^ m[i & 3];
        }
        c->in.remove(0, hdr + mk + (int)len);

        int dop = -1;
        QByteArray msg;
        switch(op)
        {
        case 0:                                 // continuation
            c->frag += payload;
            if(fin)
            {
                dop = c->fragOp;
                msg = c->frag;
                c->frag.clear();
            }
            break;
        case 1:
        case 2:
            if(fin)
            {
                dop = op;
                msg = payload;
            }
            else
            {
                c->fragOp = op;
                c->frag = payload;
            }
            break;
        case 8:                                 // close
            sendFrame(c, 8, payload.left(2));
            c->sock->flush();
            closeClient(c);
            return;
        case 9:                                 // ping
            sendFrame(c, 10, payload);
            break;
        default:
            break;
        }
        if(dop == 1)
        {
            const QStringList cmds = QString::fromUtf8(msg).split(';', Qt::SkipEmptyParts);
            for(const QString &cmd : cmds)
            {
                if(!clients.contains(c))
                    return;
                const QString t = cmd.trimmed();
                if(!t.isEmpty())
                    command(c, t);
            }
        }
        else if(dop == 2)
            binaryFrame(c, msg);
        if(!clients.contains(c))
            return;
    }
}

void TciServer::sendFrame(TciClient *c, int opcode, const QByteArray &data)
{
    QByteArray h;
    h.append((char)(0x80 | opcode));
    const quint64 n = data.size();
    if(n < 126)
        h.append((char)n);
    else if(n < 65536)
    {
        h.append((char)126);
        h.append((char)(n >> 8));
        h.append((char)(n & 0xFF));
    }
    else
    {
        h.append((char)127);
        for(int i = 7; i >= 0; i--)
            h.append((char)((n >> (8 * i)) & 0xFF));
    }
    c->sock->write(h);
    c->sock->write(data);
}

void TciServer::sendText(TciClient *c, const QString &s)
{
    if(!c->ws)
        return;
    log(false, s);
    sendFrame(c, 1, s.toUtf8());
}

void TciServer::sendAll(const QString &s)
{
    for(TciClient *c : clients)
        sendText(c, s);
}

void TciServer::sendBinary(TciClient *c, const QByteArray &d)
{
    if(!c->ws)
        return;
    if(c->sock->bytesToWrite() > 4 * 1024 * 1024)
        return;                                 // the client does not read: the stream is dropped
    sendFrame(c, 2, d);
}

// ---- the main window ----------------------------------------------------------------------------------

int TciServer::sampleRate()
{
    return (int)opt->getSampleRate();
}

int TciServer::iqRate()
{
    return opt->chbTciIq96->isChecked() ? 2 * sampleRate() : sampleRate();
}

int TciServer::modeOf0()
{
    if(sdr->rxFocus == 1 && sdr->rxLive[0].mode >= 0)
        return sdr->rxLive[0].mode;
    return sdr->pModeBut->checkedId();
}

QString TciServer::modeName(int m)
{
    const bool cw = opt->chbTciCwOut->isChecked();
    switch(m)
    {
    case LSB:  return "LSB";
    case USB:  return "USB";
    case DSB:  return "DSB";
    case CWL:  return cw ? "CW" : "CWL";
    case CWU:  return cw ? "CW" : "CWU";
    case FMN:  return "NFM";
    case AM:   return "AM";
    case SAM:  return "SAM";
    case DIGU: return "DIGU";
    case DIGL: return "DIGL";
    case FDV:  return "FDV";
    case DRM:  return "DRM";
    default:   return "USB";
    }
}

int TciServer::modeFromName(const QString &name, qint64 freq)
{
    const QString n = name.trimmed().toUpper();
    if(n == "LSB") return LSB;
    if(n == "USB") return USB;
    if(n == "DSB") return DSB;
    if(n == "CWL") return CWL;
    if(n == "CWU") return CWU;
    if(n == "CW")
    {
        if(opt->chbTciCwAuto->isChecked())
            return freq < 10000000 ? CWL : CWU;
        const int m = modeOf0();
        return (m == CWL || m == CWU) ? m : CWU;
    }
    if(n == "NFM" || n == "FM" || n == "WFM") return FMN;
    if(n == "AM") return AM;
    if(n == "SAM") return SAM;
    if(n == "DIGL") return DIGL;
    if(n == "DIGU" || n == "FT8" || n == "FT4" || n == "WSPR" || n == "JT65" || n == "JT9" || n == "RTTY"
       || n == "BPSK" || n == "PSK" || n == "DIG" || n == "DATA") return DIGU;
    if(n == "FDV" || n == "FREEDV") return FDV;
    return -1;
}

// a change of RX1 (VFO A, its mode, filter, ...): RX1 becomes the active receiver
void TciServer::focusRx1()
{
    if(sdr->rxFocus != 0)
        sdr->setRxFocus(0);
}

// the centre of the IQ stream: the device tunes RX0 to the dial frequency of VFO A (the band
// scope has its own centre, not given to the clients)
qint64 TciServer::dds()
{
    return (qint64)sdr->pGraph->pGl->GetDDSFreq() + sdr->pGraph->pGl->GetFilter();
}

// VFO A as the frequency display shows it (the zero line, in CW the signal: + pitch)
qint64 TciServer::vfoA()
{
    qint64 f = (qint64)sdr->pGraph->pGl->GetDDSFreq() + sdr->pGraph->pGl->GetFilter();
    if(sdr->rxFocus == 0)
        f += sdr->pGraph->pGl->GetPitch();
    return f;
}

qint64 TciServer::vfoB()
{
    return sdr->pVfoB->value();
}

void TciServer::setVfoA(qint64 f)
{
    if(f <= 0 || f > 2000000000 || sdr->txFreqLocked() || sdr->ui->pbLock->isChecked() || sdr->ftOn)
        return;
    focusRx1();
    const qint64 dial = f - sdr->pGraph->pGl->GetPitch();
    if(dial == (qint64)sdr->pGraph->pGl->GetDDSFreq() + sdr->pGraph->pGl->GetFilter())
        return;
    sdr->OnChangeStationFreq((int)dial);
}

void TciServer::setVfoB(qint64 f)
{
    if(f <= 0 || f > 2000000000 || sdr->txFreqLocked() || sdr->ui->pbLock->isChecked() || sdr->ftOn)
        return;
    if(f != sdr->pVfoB->value())
        sdr->pVfoB->setValue((int)f);       // -> OnVfoBChanged
}

TciServer::State TciServer::readState()
{
    State s;
    Ui::MicronSDR *ui = sdr->ui;
    s.valid = true;
    s.dds = dds();
    s.vfoA = vfoA();
    s.vfoB = vfoB();
    s.mode = modeName(modeOf0());
    s.flo = qRound(sdr->RxFilterLow);
    s.fhi = qRound(sdr->RxFilterHigh);
    s.trx = sdr->TrxMode == TX;
    s.tune = ui->pbTone->isChecked();
    s.split = ui->pbSplit->isChecked();
    s.ritOn = ui->pbRitOn->isChecked();
    s.rit = ui->sbRit->value();
    s.mute = ui->pbMute->isChecked();
    s.rx2 = ui->pbRx2->isChecked();
    s.sqlOn = ui->pbSql->isChecked();
    s.sql = ui->slSql->value();
    s.nb = ui->pbNb->isChecked();
    s.nr = ui->pbNr->isChecked();
    s.anf = ui->pbAnf->isChecked();
    s.bin = ui->pbBin->isChecked();
    s.lock = ui->pbLock->isChecked();
    s.start = ui->pbStart->isChecked();
    s.mon = ui->pbMon->isChecked();
    s.drive = ui->slDrive->value();
    s.tuneDrive = sdr->toneLevel();
    s.volDb = gainToDb(s.mute ? sdr->saveVolume : ui->slVol->value(), 100);
    s.monDb = gainToDb(ui->slMonVol->value(), 100);
    s.cwSpeed = opt->ui.sbKeyerSpeed->value();
    s.digl = opt->ui.sbDigL->value();
    s.digu = opt->ui.sbDigU->value();
    return s;
}

QStringList TciServer::stateCommands(const State &s, const State *p)
{
    QStringList o;
    auto num = [](qint64 v) { return QString::number(v); };
    if(!p || p->dds != s.dds)
        o << "dds:0," + num(s.dds);
    if(!p || p->dds != s.dds || p->vfoA != s.vfoA)
        o << "if:0,0," + num(s.vfoA - s.dds);
    if(!p || p->dds != s.dds || p->vfoB != s.vfoB)
        o << "if:0,1," + num(s.vfoB - s.dds);
    if(!p || p->vfoA != s.vfoA)
        o << "vfo:0,0," + num(s.vfoA);
    if(!p || p->vfoB != s.vfoB)
        o << "vfo:0,1," + num(s.vfoB);
    if(!p || p->vfoA != s.vfoA || p->vfoB != s.vfoB || p->split != s.split)
        o << "tx_frequency:" + num(s.split ? s.vfoB : s.vfoA);
    if(!p || p->mode != s.mode)
        o << "modulation:0," + s.mode;
    if(!p || p->flo != s.flo || p->fhi != s.fhi)
        o << "rx_filter_band:0," + num(s.flo) + "," + num(s.fhi);
    if(!p || p->split != s.split)
        o << "split_enable:0," + b2s(s.split);
    if(!p || p->ritOn != s.ritOn)
        o << "rit_enable:0," + b2s(s.ritOn);
    if(!p || p->rit != s.rit)
        o << "rit_offset:0," + num(s.rit);
    if(!p || p->rx2 != s.rx2)
        o << "rx_channel_enable:0,1," + b2s(s.rx2);
    if(!p || p->drive != s.drive)
        o << "drive:0," + num(s.drive);
    if(!p || p->tuneDrive != s.tuneDrive)
        o << "tune_drive:0," + num(s.tuneDrive);
    if(!p || p->volDb != s.volDb)
        o << "volume:" + num(s.volDb);
    if(!p || p->mute != s.mute)
        o << "mute:" + b2s(s.mute) << "rx_mute:0," + b2s(s.mute);
    if(!p || p->mon != s.mon)
        o << "mon_enable:" + b2s(s.mon);
    if(!p || p->monDb != s.monDb)
        o << "mon_volume:" + num(s.monDb);
    if(!p || p->sqlOn != s.sqlOn)
        o << "sql_enable:0," + b2s(s.sqlOn);
    if(!p || p->sql != s.sql)
        o << "sql_level:0," + num(s.sql);
    if(!p || p->nb != s.nb)
        o << "rx_nb_enable:0," + b2s(s.nb);
    if(!p || p->nr != s.nr)
        o << "rx_nr_enable:0," + b2s(s.nr);
    if(!p || p->anf != s.anf)
        o << "rx_anf_enable:0," + b2s(s.anf);
    if(!p || p->bin != s.bin)
        o << "rx_bin_enable:0," + b2s(s.bin);
    if(!p || p->lock != s.lock)
        o << "lock:0," + b2s(s.lock);
    if(!p || p->cwSpeed != s.cwSpeed)
        o << "cw_macros_speed:" + num(s.cwSpeed) << "cw_keyer_speed:" + num(s.cwSpeed);
    if(!p || p->digl != s.digl)
        o << "digl_offset:" + num(s.digl);
    if(!p || p->digu != s.digu)
        o << "digu_offset:" + num(s.digu);
    if(!p || p->trx != s.trx)
        o << "trx:0," + b2s(s.trx);
    if(!p || p->tune != s.tune)
        o << "tune:0," + b2s(s.tune);
    if(p && p->start != s.start)
        o << (s.start ? "start" : "stop");
    return o;
}

void TciServer::sendInit(TciClient *c)
{
    const int half = sampleRate() / 2;
    sendText(c, QString("protocol:%1,2.0;").arg(opt->chbTciEmuProto->isChecked() ? "ExpertSDR3" : "MicronSDR"));
    sendText(c, QString("device:%1;").arg(opt->chbTciEmuDev->isChecked() ? "SunSDR2PRO" : "Micron-TRX"));
    sendText(c, "receive_only:false;");
    sendText(c, "trx_count:1;");
    sendText(c, "channels_count:2;");
    sendText(c, "vfo_limits:0,35000000;");
    sendText(c, QString("if_limits:%1,%2;").arg(-half).arg(half));
    sendText(c, QString("modulations_list:AM,SAM,DSB,LSB,USB,%1NFM,DIGL,DIGU,FDV;")
                    .arg(opt->chbTciCwOut->isChecked() ? "CW," : "CWL,CWU,"));
    if(!last.valid)
    {
        last = readState();             // the state timer sends the changes after this only
    }
    if(opt->chbTciInitState->isChecked())
    {
        const State s = readState();
        for(const QString &x : stateCommands(s, 0))
            sendText(c, x + ";");
    }
    else
    {
        sendText(c, "vfo:0,0," + QString::number(vfoA()) + ";");
        sendText(c, "modulation:0," + modeName(modeOf0()) + ";");
    }
    sendText(c, "xit_enable:0,false;");
    sendText(c, "xit_offset:0,0;");
    sendText(c, "rx_enable:0,true;");
    sendText(c, "tx_enable:0,true;");
    sendText(c, "agc_mode:0,normal;");
    sendText(c, QString("iq_samplerate:%1;").arg(iqRate()));
    sendText(c, QString("audio_samplerate:%1;").arg(c->audioRate));
    sendText(c, "audio_stream_sample_type:float32;");
    sendText(c, QString("audio_stream_channels:%1;").arg(c->channels));
    sendText(c, QString("audio_stream_samples:%1;").arg(c->samples));
    sendText(c, QString("tx_stream_audio_buffering:%1;").arg(c->txBufMs));
    sendText(c, "iq_stop:0;");
    sendText(c, "audio_stop:0;");
    sendText(c, sdr->ui->pbStart->isChecked() ? "start;" : "stop;");
    sendText(c, "ready;");
}

// the state: changes to all the clients (the changes made here and by the clients)
void TciServer::onStateTimer()
{
    if(clients.isEmpty())
    {
        last.valid = false;
        return;
    }
    // MOX released here (button, PTT): the TX audio of the client stops
    if(txByTci && !sdr->ui->pbMox->isChecked() && sdr->TrxMode != TX)
    {
        txByTci = false;
        txStop();
    }
    // TX watchdog: a transmission of a client, no message from the clients for 2 minutes
    // (TCI Remote sends keepalive every 30 s): back to receive
    if(txByTci && clock.elapsed() - lastMsgMs > 120000)
    {
        qWarning() << "TCI: no message for 2 minutes during the transmission - back to receive";
        txRelease();
    }
    const State s = readState();
    const QStringList o = stateCommands(s, last.valid ? &last : 0);
    last = s;
    for(const QString &x : o)
        sendAll(x + ";");
}

// ---- commands -----------------------------------------------------------------------------------------------

void TciServer::command(TciClient *c, const QString &cmdIn)
{
    lastMsgMs = clock.elapsed();
    log(true, cmdIn);
    const int colon = cmdIn.indexOf(':');
    const QString name = (colon < 0 ? cmdIn : cmdIn.left(colon)).trimmed().toLower();
    QStringList a;
    if(colon >= 0)
    {
        a = cmdIn.mid(colon + 1).split(',');
        for(QString &x : a)
            x = x.trimmed();
    }
    const int n = a.size();
    auto i0 = [&](int k) { return k < n ? a[k].toInt() : 0; };
    auto l0 = [&](int k) { return k < n ? a[k].toLongLong() : 0LL; };
    auto reply = [&](const QString &s) { sendText(c, s + ";"); };
    Ui::MicronSDR *ui = sdr->ui;
    bool changed = false;           // a setting: its echo to all at once

    if(name == "vfo")
    {
        const int ch = i0(1);
        if(n >= 3)
        {
            if(ch == 0)
                setVfoA(l0(2));
            else if(ch == 1)
                setVfoB(l0(2));
            changed = true;
        }
        else
            reply(QString("vfo:%1,%2,%3").arg(i0(0)).arg(ch).arg(ch == 1 ? vfoB() : vfoA()));
    }
    else if(name == "dds")
    {
        if(n >= 2)
        {
            if(l0(1) > 0)
                setVfoA(l0(1) + (sdr->rxFocus == 0 ? sdr->pGraph->pGl->GetPitch() : 0));     // the IQ centre = the dial
            changed = true;
        }
        else
            reply("dds:0," + QString::number(dds()));
    }
    else if(name == "if")
    {
        const int ch = i0(1);
        if(n >= 3)
        {
            const qint64 off = l0(2);
            if(ch == 0)
                setVfoA(dds() + off);
            else if(ch == 1)
                setVfoB(dds() + off);
            changed = true;
        }
        else
            reply(QString("if:0,%1,%2").arg(ch).arg((ch == 1 ? vfoB() : vfoA()) - dds()));
    }
    else if(name == "modulation")
    {
        if(n >= 2)
        {
            const int m = modeFromName(a[1], vfoA());
            if(m >= 0 && sdr->TrxMode != TX && !sdr->ftOn && m != modeOf0() && sdr->pModeBut->button(m)
               && sdr->pModeBut->button(m)->isEnabled())
            {
                focusRx1();
                sdr->OnChangeMode(m);
            }
            changed = true;
        }
        else
            reply(QString("modulation:%1,").arg(i0(0)) + modeName(modeOf0()));
    }
    else if(name == "rx_filter_band")
    {
        if(n >= 3)
        {
            const int lo = i0(1), hi = i0(2);
            focusRx1();
            const int m = sdr->pModeBut->checkedId();
            if(hi > lo && m != FDV && sdr->pFiltBut->button(8) && sdr->TrxMode != TX && !sdr->ftOn)
            {
                OPT_BAND &b = sdr->OptBands[sdr->CurrentBandIndex];
                b.Mode[b.CurrentModeIndex].VarFilterL = lo;
                b.Mode[b.CurrentModeIndex].VarFilterH = hi;
                sdr->OnChangeFilter(8);
            }
            changed = true;
        }
        else
            reply(QString("rx_filter_band:%1,%2,%3").arg(i0(0)).arg(qRound(sdr->RxFilterLow)).arg(qRound(sdr->RxFilterHigh)));
    }
    else if(name == "trx")
    {
        if(n >= 2)
        {
            setTrx(c, s2b(a[1]), n >= 3 && a[2].toLower() == "tci");
            changed = true;
        }
        else
            reply("trx:0," + b2s(sdr->TrxMode == TX));
    }
    else if(name == "tune")
    {
        if(n >= 2)
        {
            const bool on = s2b(a[1]);
            if(on != ui->pbTone->isChecked() && (ui->pbTone->isEnabled() || !on))
            {
                ui->pbTone->setChecked(on);
                sdr->OnTune();
            }
            changed = true;
        }
        else
            reply("tune:0," + b2s(ui->pbTone->isChecked()));
    }
    else if(name == "drive" || name == "tune_drive")
    {
        // drive: the Drive, tune_drive: the TONE level (both of the band transmitted on)
        // drive:trx,value (2.0) or drive:value (1.x); drive:trx (0 / 1) reads
        const bool tune = (name == "tune_drive");
        int v = -1;
        if(n >= 2)
            v = i0(1);
        else if(n == 1 && i0(0) > 1)
            v = i0(0);
        if(v >= 0)
        {
            if(tune)
                sdr->setToneLevel(v);
            else if(!sdr->driveTone)
                ui->slDrive->setValue(qBound(0, v, 99));                 // -> OnDrive
            else
            {
                sdr->driveBand[sdr->driveSlotOf(sdr->txFreqNow())] = qBound(0, v, 99);
                sdr->updateTxLevel();
            }
            changed = true;
        }
        else
            reply(name + ":0," + QString::number(tune ? sdr->toneLevel()
                                                      : sdr->driveBand[sdr->driveSlotOf(sdr->txFreqNow())]));
    }
    else if(name == "split_enable")
    {
        if(n >= 2)
        {
            const bool on = s2b(a[1]);
            if(on != ui->pbSplit->isChecked() && ui->pbSplit->isEnabled())
            {
                ui->pbSplit->setChecked(on);
                sdr->OnSplit(on);
            }
            changed = true;
        }
        else
            reply("split_enable:0," + b2s(ui->pbSplit->isChecked()));
    }
    else if(name == "rit_enable")
    {
        if(n >= 2)
        {
            if(ui->pbRitOn->isEnabled())
                ui->pbRitOn->setChecked(s2b(a[1]));
            changed = true;
        }
        else
            reply("rit_enable:0," + b2s(ui->pbRitOn->isChecked()));
    }
    else if(name == "rit_offset")
    {
        if(n >= 2)
        {
            ui->sbRit->setValue(i0(1));
            changed = true;
        }
        else
            reply("rit_offset:0," + QString::number(ui->sbRit->value()));
    }
    else if(name == "xit_enable")
        reply("xit_enable:0,false");            // no XIT
    else if(name == "xit_offset")
        reply("xit_offset:0,0");
    else if(name == "rx_enable")
        reply(QString("rx_enable:%1,true").arg(i0(0)));
    else if(name == "tx_enable")
        reply(QString("tx_enable:%1,%2").arg(i0(0)).arg(b2s(i0(0) == 0)));
    else if(name == "rx_channel_enable")
    {
        const int ch = i0(1);
        if(n >= 3 && ch == 1)
        {
            const bool on = s2b(a[2]);
            if(on != ui->pbRx2->isChecked() && ui->pbRx2->isEnabled() && sdr->TrxMode != TX)
                sdr->OnRx2(on);
            changed = true;
        }
        else
            reply(QString("rx_channel_enable:0,%1,%2").arg(ch).arg(b2s(ch == 0 || ui->pbRx2->isChecked())));
    }
    else if(name == "rx_volume")
    {
        // rx_volume:trx,channel[,dB]: the volume (one for both receivers)
        if(n >= 3)
        {
            if(ui->slVol->isEnabled())
                ui->slVol->setValue(dbToGain(a[2].toDouble(), 100));
            changed = true;
        }
        else
            reply(QString("rx_volume:%1,%2,%3").arg(i0(0)).arg(i0(1)).arg(gainToDb(ui->slVol->value(), 100)));
    }
    else if(name == "volume" || name == "mon_volume")
    {
        QSlider *sl = (name == "volume") ? ui->slVol : ui->slMonVol;
        if(n >= 1 && !a[0].isEmpty())
        {
            if(sl->isEnabled())
                sl->setValue(qMin(sl->maximum(), dbToGain(a[0].toDouble(), 100)));
            changed = true;
        }
        else
            reply(name + ":" + QString::number(gainToDb(sl->value(), 100)));
    }
    else if(name == "mute" || name == "rx_mute")
    {
        const int k = (name == "mute") ? 0 : 1;
        // mute:0 (a number: the trx) reads, as TCI Remote asks it
        const bool numeric = (name == "mute") && n == 1 && (a[0] == "0" || a[0] == "1");
        if(n > k && !a[k].isEmpty() && !numeric)
        {
            const bool on = s2b(a[k]);
            if(on != ui->pbMute->isChecked())
                sdr->OnMute(on);
            changed = true;
        }
        else
            reply(name == "mute" ? "mute:" + b2s(ui->pbMute->isChecked()) : "rx_mute:0," + b2s(ui->pbMute->isChecked()));
    }
    else if(name == "mon_enable")
    {
        if(n >= 1 && !a[0].isEmpty())
        {
            const bool on = s2b(a[0]);
            if(on != ui->pbMon->isChecked())
                ui->pbMon->click();
            changed = true;
        }
        else
            reply("mon_enable:" + b2s(ui->pbMon->isChecked()));
    }
    else if(name == "sql_enable")
    {
        if(n >= 2)
        {
            focusRx1();
            sdr->OnSql(s2b(a[1]));
            changed = true;
        }
        else
            reply("sql_enable:0," + b2s(ui->pbSql->isChecked()));
    }
    else if(name == "sql_level")
    {
        if(n >= 2)
        {
            focusRx1();
            sdr->OnSql(qBound(ui->slSql->minimum(), qRound(a[1].toDouble()), ui->slSql->maximum()));
            changed = true;
        }
        else
            reply("sql_level:0," + QString::number(ui->slSql->value()));
    }
    else if(name == "rx_nb_enable" || name == "rx_nr_enable" || name == "rx_anf_enable" || name == "rx_bin_enable")
    {
        QAbstractButton *b = (name == "rx_nb_enable") ? (QAbstractButton *)ui->pbNb
                           : (name == "rx_nr_enable") ? (QAbstractButton *)ui->pbNr
                           : (name == "rx_anf_enable") ? (QAbstractButton *)ui->pbAnf : (QAbstractButton *)ui->pbBin;
        if(n >= 2)
        {
            const bool on = s2b(a[1]);
            focusRx1();
            if(on != b->isChecked() && b->isEnabled())
            {
                if(b == ui->pbNb) sdr->OnNb(on);
                else if(b == ui->pbNr) sdr->OnNr(on);
                else if(b == ui->pbAnf) sdr->OnAnf(on);
                else sdr->OnBin(on);
            }
            changed = true;
        }
        else
            reply(name + ":0," + b2s(b->isChecked()));
    }
    else if(name == "lock" || name == "vfo_lock")
    {
        const int k = (name == "lock") ? 1 : 2;
        if(n > k)
        {
            const bool on = s2b(a[k]);
            if(on != ui->pbLock->isChecked() && ui->pbLock->isEnabled())
                sdr->OnLock(on);
            changed = true;
        }
        else
            reply(name == "lock" ? "lock:0," + b2s(ui->pbLock->isChecked())
                                 : QString("vfo_lock:0,%1,%2").arg(i0(1)).arg(b2s(ui->pbLock->isChecked())));
    }
    else if(name == "start" || name == "stop")
    {
        const bool on = (name == "start");
        if(on != ui->pbStart->isChecked())
            sdr->OnStart(on);
        changed = true;
    }
    else if(name == "rx_smeter")
        reply(QString("rx_smeter:0,%1,%2").arg(i0(1)).arg(qRound(rxDbm)));
    else if(name == "rx_sensors_enable" || name == "tx_sensors_enable")
    {
        const bool rx = (name == "rx_sensors_enable");
        bool &on = rx ? c->rxSens : c->txSens;
        int &ms = rx ? c->rxSensMs : c->txSensMs;
        // name:bool[,ms] or name:trx,bool[,ms] (TCI Remote)
        int k = 0;
        if(n >= 2 && (a[0] == "0" || a[0] == "1") && !a[1].isEmpty() && !a[1][0].isDigit())
            k = 1;
        if(n > k && !a[k].isEmpty())
        {
            on = s2b(a[k]);
            if(n > k + 1)
                ms = qBound(30, a[k + 1].toInt(), 1000);
        }
        reply(name + ":" + b2s(on) + "," + QString::number(ms));
    }
    else if(name == "cw_keyer_speed" || name == "cw_macros_speed")
    {
        if(n >= 1 && !a[0].isEmpty())
        {
            opt->ui.sbKeyerSpeed->setValue(i0(0));      // -> sendKeyer
            changed = true;
        }
        else
            reply(name + ":" + QString::number(opt->ui.sbKeyerSpeed->value()));
    }
    else if(name == "digl_offset" || name == "digu_offset")
    {
        QSpinBox *sb = (name == "digl_offset") ? opt->ui.sbDigL : opt->ui.sbDigU;
        if(n >= 1 && !a[0].isEmpty())
        {
            sb->setValue(i0(0));
            changed = true;
        }
        else
            reply(name + ":" + QString::number(sb->value()));
    }
    else if(name == "iq_samplerate")
        reply(QString("iq_samplerate:%1").arg(iqRate()));          // fixed: the receiver IQ rate (x 2)
    else if(name == "audio_samplerate")
    {
        if(n >= 1 && !a[0].isEmpty())
        {
            const int r = i0(0);
            if(r == 48000 || r == 24000 || r == 16000 || r == 12000 || r == 8000)
            {
                c->audioRate = r;
                c->decL.setFactor(48000 / r);
                c->decR.setFactor(48000 / r);
                c->pend.clear();
            }
        }
        reply(QString("audio_samplerate:%1").arg(c->audioRate));
    }
    else if(name == "audio_stream_sample_type")
    {
        static const char *t[4] = { "int16", "int24", "int32", "float32" };
        if(n >= 1 && !a[0].isEmpty())
        {
            for(int k = 0; k < 4; k++)
                if(a[0].toLower() == t[k])
                    c->sampleType = k;
            c->modernTx = true;
        }
        reply(QString("audio_stream_sample_type:%1").arg(t[c->sampleType]));
    }
    else if(name == "audio_stream_channels")
    {
        if(n >= 1 && !a[0].isEmpty())
        {
            c->channels = qBound(1, i0(0), 2);
            c->modernTx = true;
        }
        reply(QString("audio_stream_channels:%1").arg(c->channels));
    }
    else if(name == "audio_stream_samples")
    {
        if(n >= 1 && !a[0].isEmpty())
        {
            c->samples = qBound(64, i0(0), 16384);
            c->modernTx = true;
        }
        reply(QString("audio_stream_samples:%1").arg(c->samples));
    }
    else if(name == "tx_stream_audio_buffering")
    {
        if(n >= 1 && !a[0].isEmpty())
            c->txBufMs = qBound(0, i0(0), 1000);
        reply(QString("tx_stream_audio_buffering:%1").arg(c->txBufMs));
    }
    else if(name == "iq_start" || name == "iq_stop")
    {
        if(i0(0) == 0)
        {
            c->iqOn = (name == "iq_start");
            updateWants();
        }
        reply(name + ":" + QString::number(i0(0)));
    }
    else if(name == "audio_start" || name == "audio_stop")
    {
        if(i0(0) == 0)
        {
            c->audioOn = (name == "audio_start");
            c->pend.clear();
            c->decL.reset();
            c->decR.reset();
            updateWants();
        }
        reply(name + ":" + QString::number(i0(0)));
    }
    else if(name == "set_in_focus")
    {
        sdr->raise();
        sdr->activateWindow();
    }
    // spot, spot_delete, spot_clear, app_focus, agc_*, cw_macros, keyer, ...: not supported

    if(changed)
        onStateTimer();             // the result to all the clients at once
}

// trx: on / off; tci: the TX audio comes from this client
void TciServer::setTrx(TciClient *c, bool on, bool tciAudio)
{
    Ui::MicronSDR *ui = sdr->ui;
    if(!on)
    {
        txStop();
        if(ui->pbTone->isChecked())
        {
            ui->pbTone->setChecked(false);
            sdr->OnTune();
        }
        else if(ui->pbMox->isChecked())
        {
            ui->pbMox->setChecked(false);
            sdr->onMoxClicked(false);
        }
        txByTci = false;
        return;
    }
    if(tciAudio)
    {
        if(!txActive.load())
        {
            txRing.reset();                     // the audio thread does not read it now
            chronoOut = 0;
        }
        txOwner = c;
        const int f = 48000 / qMax(8000, c->audioRate);
        if(txUpRate != c->audioRate)
        {
            txUp.setFactor(f);
            txUpRate = c->audioRate;
        }
        txActive.store(true, std::memory_order_release);
        onStreamTimer();                        // the first TX_CHRONO requests now
    }
    else
        txStop();
    if(!ui->pbMox->isChecked())
    {
        if(!ui->pbMox->isEnabled())
        {
            txStop();
            return;
        }
        ui->pbMox->setChecked(true);
        sdr->onMoxClicked(true);
        if(!ui->pbMox->isChecked())             // not allowed (band, not started, ...)
        {
            txStop();
            return;
        }
    }
    txByTci = true;
}

void TciServer::txRelease()
{
    txStop();
    if(!txByTci)
        return;
    txByTci = false;
    Ui::MicronSDR *ui = sdr->ui;
    if(ui->pbTone->isChecked())
    {
        ui->pbTone->setChecked(false);
        sdr->OnTune();
    }
    else if(ui->pbMox->isChecked())
    {
        ui->pbMox->setChecked(false);
        sdr->onMoxClicked(false);
    }
}

void TciServer::txStop()
{
    txActive.store(false, std::memory_order_release);
    txOwner = 0;
    chronoOut = 0;
}

// ---- streams --------------------------------------------------------------------------------------------------

void TciServer::updateWants()
{
    bool au = false, iqw = false;
    for(TciClient *c : clients)
    {
        au |= c->audioOn;
        iqw |= c->iqOn;
    }
    // the rings are emptied before the audio thread starts to write them again
    if(au && !wantAudio.load())
        rxRing.reset();
    if(iqw && !wantIq.load())
    {
        iqRing.reset();
        iqUpI.reset();
        iqUpQ.reset();
    }
    wantAudio.store(au, std::memory_order_release);
    wantIq.store(iqw, std::memory_order_release);
}

void TciServer::rxAudio(const float *l, const float *r, unsigned long n)
{
    if(!wantAudio.load(std::memory_order_acquire))
        return;
    static float tmp[2 * 8192];
    if(n > 8192)
        n = 8192;
    for(unsigned long i = 0; i < n; i++)
    {
        tmp[2 * i] = l[i];
        tmp[2 * i + 1] = r[i];
    }
    rxRing.write(tmp, (int)(2 * n));
}

void TciServer::iq(const float *l, const float *r, unsigned long n)
{
    if(!wantIq.load(std::memory_order_acquire))
        return;
    static float tmp[2 * 8192];
    if(n > 8192)
        n = 8192;
    const bool sw = swapIq.load(std::memory_order_relaxed);
    for(unsigned long i = 0; i < n; i++)
    {
        // the receiver convention: right = I, left = Q
        tmp[2 * i] = sw ? l[i] : r[i];
        tmp[2 * i + 1] = sw ? r[i] : l[i];
    }
    iqRing.write(tmp, (int)(2 * n));
}

void TciServer::txAudio(float *l, float *r, unsigned long n)
{
    if(!txActive.load(std::memory_order_acquire))
        return;
    const int got = txRing.read(l, (int)n);
    for(unsigned long i = got; i < n; i++)
        l[i] = 0.0f;                            // underrun: silence
    memcpy(r, l, sizeof(float) * n);
}

QByteArray TciServer::streamHeader(int rx, int rate, int type, int length, int stream, int channels)
{
    QByteArray h(64, 0);
    quint32 v[8] = { (quint32)rx, (quint32)rate, (quint32)type, 0, 0, (quint32)length, (quint32)stream, (quint32)channels };
    for(int i = 0; i < 8; i++)
        for(int k = 0; k < 4; k++)
            h[i * 4 + k] = (char)((v[i] >> (8 * k)) & 0xFF);     // little endian
    return h;
}

void TciServer::sendRxAudio(TciClient *c, const float *st, int frames)
{
    const int ch = c->channels;
    const int values = frames * ch;
    static const int bytes[4] = { 2, 3, 4, 4 };
    QByteArray d = streamHeader(0, c->audioRate, c->sampleType, values, ST_RX_AUDIO, ch);
    const int off = d.size();
    d.resize(off + values * bytes[c->sampleType]);
    char *p = d.data() + off;
    for(int i = 0; i < frames; i++)
    {
        for(int k = 0; k < ch; k++)
        {
            float x = (ch == 1) ? 0.5f * (st[2 * i] + st[2 * i + 1]) : st[2 * i + k];
            if(c->sampleType == FMT_FLOAT32)
            {
                memcpy(p, &x, 4);
                p += 4;
                continue;
            }
            x = qBound(-1.0f, x, 1.0f);
            if(c->sampleType == FMT_INT16)
            {
                const qint16 s = (qint16)lrintf(x * 32767.0f);
                *p++ = (char)(s & 0xFF);
                *p++ = (char)((s >> 8) & 0xFF);
            }
            else if(c->sampleType == FMT_INT24)
            {
                const qint32 s = (qint32)lrintf(x * 8388607.0f);
                *p++ = (char)(s & 0xFF);
                *p++ = (char)((s >> 8) & 0xFF);
                *p++ = (char)((s >> 16) & 0xFF);
            }
            else
            {
                const qint32 s = (qint32)llrint((double)x * 2147483647.0);
                *p++ = (char)(s & 0xFF);
                *p++ = (char)((s >> 8) & 0xFF);
                *p++ = (char)((s >> 16) & 0xFF);
                *p++ = (char)((s >> 24) & 0xFF);
            }
        }
    }
    sendBinary(c, d);
}

void TciServer::onStreamTimer()
{
    const qint64 now = clock.elapsed();
    // the receiver audio
    if(wantAudio.load())
    {
        std::vector<float> st(rxRing.avail() & ~1);
        const int got = rxRing.read(st.data(), (int)st.size());
        const int frames = got / 2;
        std::vector<float> l(frames), r(frames), dl(frames + 1), dr(frames + 1);
        for(int i = 0; i < frames; i++)
        {
            l[i] = st[2 * i];
            r[i] = st[2 * i + 1];
        }
        for(TciClient *c : clients)
        {
            if(!c->audioOn || !c->ws)
                continue;
            const int k = c->decL.decimate(l.data(), frames, dl.data());
            c->decR.decimate(r.data(), frames, dr.data());
            const size_t o = c->pend.size();
            c->pend.resize(o + 2 * k);
            for(int i = 0; i < k; i++)
            {
                c->pend[o + 2 * i] = dl[i];
                c->pend[o + 2 * i + 1] = dr[i];
            }
            size_t pos = 0;
            while(c->pend.size() - pos >= (size_t)(2 * c->samples))
            {
                sendRxAudio(c, c->pend.data() + pos, c->samples);
                pos += 2 * c->samples;
            }
            c->pend.erase(c->pend.begin(), c->pend.begin() + pos);
            if(c->pend.size() > (size_t)(2 * 48000))        // a client that never gets a full packet
                c->pend.clear();
        }
    }
    // the receiver IQ
    if(wantIq.load())
    {
        std::vector<float> iqd(iqRing.avail() & ~1);
        int got = iqRing.read(iqd.data(), (int)iqd.size());
        if(opt->chbTciIq96->isChecked() && got > 0)
        {
            // 96 kHz: I and Q interpolated by 2 (the spectrum: the 48 kHz in the middle)
            const int m = got / 2;
            std::vector<float> i1(m), q1(m), i2(2 * m), q2(2 * m);
            for(int k = 0; k < m; k++)
            {
                i1[k] = iqd[2 * k];
                q1[k] = iqd[2 * k + 1];
            }
            iqUpI.interpolate(i1.data(), m, i2.data());
            iqUpQ.interpolate(q1.data(), m, q2.data());
            iqd.resize(4 * m);
            for(int k = 0; k < 2 * m; k++)
            {
                iqd[2 * k] = i2[k];
                iqd[2 * k + 1] = q2[k];
            }
            got = 4 * m;
        }
        const int chunk = 2 * 2048;
        for(int pos = 0; pos < got; pos += chunk)
        {
            const int len = qMin(chunk, got - pos);
            QByteArray d = streamHeader(0, iqRate(), FMT_FLOAT32, len, ST_IQ, 2);
            d.append((const char *)(iqd.data() + pos), len * 4);
            for(TciClient *c : clients)
                if(c->iqOn)
                    sendBinary(c, d);
        }
    }
    // the TX audio of the client: TX_CHRONO requests while its queue is short
    if(txActive.load() && txOwner && clients.contains(txOwner))
    {
        TciClient *c = txOwner;
        const int rate = qMax(8000, c->audioRate);
        const int per48 = (int)((qint64)c->samples * 48000 / rate);
        const int bufMs = qMax(50, c->txBufMs);
        const int target = qMax(4 * 480, (bufMs + 50) * 48);
        if(chronoOut > 0 && now - chronoLastMs > qMax(250, bufMs * 4))
            chronoOut = 0;                      // lost: ask again
        int future = txRing.avail() + chronoOut * per48;
        while(future < target && chronoOut < 64)
        {
            const int len = c->modernTx ? c->samples * c->channels : c->samples;
            sendBinary(c, streamHeader(0, rate, c->sampleType, len, ST_TX_CHRONO, c->channels));
            chronoOut++;
            chronoLastMs = now;
            future += per48;
        }
    }
    // sensors
    for(TciClient *c : clients)
    {
        if(c->rxSens && now >= c->rxSensNext)
        {
            c->rxSensNext = now + c->rxSensMs;
            const QString v = QString::number(rxDbm, 'f', 1);
            sendText(c, "rx_sensors:0," + v + ";");
            sendText(c, "rx_channel_sensors:0,0," + v + ";");
            sendText(c, "rx_smeter:0," + v + ";");             // TCI Remote
        }
        if(c->txSens && now >= c->txSensNext && sdr->TrxMode == TX)
        {
            c->txSensNext = now + c->txSensMs;
            const int p = sdr->pSdrCtrl->outPowerByte();
            const int s = sdr->pSdrCtrl->swrByte();
            const double w = (p & 0x80) ? (p & 0x7F) / 10.0 : (double)(p & 0x7F);
            const double mic = (sdr->dspTxOpened && !sdr->cwModeSent) ? sdr->pDspTx->CalculateMeters(MIC) : -60.0;
            sendText(c, QString("tx_sensors:0,%1,%2,%3,%4;").arg(mic, 0, 'f', 1).arg(w, 0, 'f', 1)
                            .arg(w, 0, 'f', 1).arg(s >= 10 ? s / 10.0 : 1.0, 0, 'f', 1));
        }
    }
}

// a binary frame of a client: the TX audio (an answer to TX_CHRONO)
void TciServer::binaryFrame(TciClient *c, const QByteArray &d)
{
    if(d.size() < 64)
        return;
    auto u32 = [&](int off) {
        const unsigned char *p = (const unsigned char *)d.constData() + off;
        return (quint32)p[0] | ((quint32)p[1] << 8) | ((quint32)p[2] << 16) | ((quint32)p[3] << 24);
    };
    int rate = (int)u32(4);
    const int type = (int)u32(8);
    const int length = (int)u32(20);
    const int stream = (int)u32(24);
    const int hch = (int)u32(28);
    if(stream != ST_TX_AUDIO || length <= 0 || type < 0 || type > 3)
        return;
    if(chronoOut > 0)
        chronoOut--;
    if(c != txOwner || !txActive.load())
        return;
    static const int bytes[4] = { 2, 3, 4, 4 };
    const int bps = bytes[type];
    const int have = (d.size() - 64) / bps;
    int ch, count;
    if(hch == 1 || hch == 2)
    {
        ch = hch;
        count = qMin(length, have);
    }
    else
    {
        // older clients (JTDX): no channels field; twice the length = stereo
        ch = (have >= 2 * length) ? 2 : 1;
        count = qMin(length, have);
    }
    if(ch > 1)
        count -= count % ch;
    if(count <= 0)
        return;
    const unsigned char *p = (const unsigned char *)d.constData() + 64;
    auto sample = [&](int i) -> float {
        const unsigned char *q = p + i * bps;
        float x;
        switch(type)
        {
        case FMT_INT16: x = (qint16)(q[0] | (q[1] << 8)) / 32768.0f; break;
        case FMT_INT24:
        {
            qint32 v = q[0] | (q[1] << 8) | (q[2] << 16);
            if(v & 0x800000)
                v |= (qint32)0xFF000000;
            x = v / 8388608.0f;
            break;
        }
        case FMT_INT32: x = (qint32)(q[0] | (q[1] << 8) | (q[2] << 16) | ((quint32)q[3] << 24)) / 2147483648.0f; break;
        default: memcpy(&x, q, 4); break;
        }
        if(!std::isfinite(x))
            x = 0.0f;
        return qBound(-4.0f, x, 4.0f);
    };
    const int frames = count / ch;
    const int sel = opt->cbTciTxCh->currentIndex();     // 0 L+R, 1 L, 2 R
    std::vector<float> mono(frames);
    for(int i = 0; i < frames; i++)
    {
        if(ch == 1)
            mono[i] = sample(i);
        else if(sel == 1)
            mono[i] = sample(2 * i);
        else if(sel == 2)
            mono[i] = sample(2 * i + 1);
        else
            mono[i] = 0.5f * (sample(2 * i) + sample(2 * i + 1));
    }
    if(rate != 48000 && rate != 24000 && rate != 16000 && rate != 12000 && rate != 8000)
        rate = c->audioRate;
    if(rate != txUpRate)
    {
        txUp.setFactor(48000 / rate);
        txUpRate = rate;
    }
    std::vector<float> up(frames * txUp.factor());
    const int k = txUp.interpolate(mono.data(), frames, up.data());
    txRing.write(up.data(), k);
}
