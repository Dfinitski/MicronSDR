// see RemoteLink.h
#include "RemoteLink.h"
#include <QTcpSocket>
#include <QLibrary>
#include <QElapsedTimer>
#include <QDateTime>
#include <QDebug>
#include <QtEndian>
#include <QRandomGenerator>
#include <cmath>
#include <cstring>
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include "miniz/miniz.h"

#ifdef MICRON_TLS
// the secure connection (wss://, a station at the relay micronsdr.com): mbedTLS (Apache-2.0) of
// micron-server, linked in (MicronSDR.pro) - no OpenSSL DLLs needed
#include <mbedtls/ssl.h>
#include <mbedtls/entropy.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/x509_crt.h>
#include <mbedtls/error.h>
#include <mbedtls/net_sockets.h>
#include <psa/crypto.h>
#include "ca_roots.h"

namespace {
// TLS 1.2 client over a connected QTcpSocket, in the blocking style of the link thread
struct TlsClient
{
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    mbedtls_x509_crt ca;
    mbedtls_entropy_context ent;
    mbedtls_ctr_drbg_context drbg;
    QTcpSocket *s = 0;
    bool inited = false;

    static int bioSend(void *ctx, const unsigned char *b, size_t n)
    {
        TlsClient *t = (TlsClient *)ctx;
        const qint64 w = t->s->write((const char *)b, (qint64)n);
        if(w < 0)
            return MBEDTLS_ERR_NET_SEND_FAILED;
        t->s->flush();
        return (int)w;
    }
    static int bioRecv(void *ctx, unsigned char *b, size_t n)
    {
        TlsClient *t = (TlsClient *)ctx;
        if(t->s->bytesAvailable() <= 0)
            return t->s->state() == QAbstractSocket::ConnectedState ? MBEDTLS_ERR_SSL_WANT_READ
                                                                     : MBEDTLS_ERR_NET_RECV_FAILED;
        const qint64 r = t->s->read((char *)b, (qint64)n);
        return r <= 0 ? MBEDTLS_ERR_SSL_WANT_READ : (int)r;
    }
    static QString errText(int e)
    {
        char b[160];
        mbedtls_strerror(e, b, sizeof(b));
        return QString::fromLatin1(b);
    }
    // the handshake on the connected socket; the name of the relay is checked
    bool start(QTcpSocket *sock, const QString &host, QString *why, int ms)
    {
        s = sock;
        psa_crypto_init();
        mbedtls_ssl_init(&ssl);
        mbedtls_ssl_config_init(&conf);
        mbedtls_x509_crt_init(&ca);
        mbedtls_entropy_init(&ent);
        mbedtls_ctr_drbg_init(&drbg);
        inited = true;
        const char *pers = "MicronSDR";
        int r = mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &ent, (const unsigned char *)pers, strlen(pers));
        if(r == 0)
            r = mbedtls_x509_crt_parse(&ca, (const unsigned char *)CA_ROOTS_PEM, sizeof(CA_ROOTS_PEM));
        if(r == 0)
            r = mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM,
                                            MBEDTLS_SSL_PRESET_DEFAULT);
        if(r != 0)
        {
            *why = "TLS: " + errText(r);
            return false;
        }
        mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_REQUIRED);
        mbedtls_ssl_conf_ca_chain(&conf, &ca, 0);
        mbedtls_ssl_conf_rng(&conf, mbedtls_ctr_drbg_random, &drbg);
        // TLS 1.2: every web server has it (the TLS 1.3 of mbedTLS hands its session tickets to
        // the reads as errors)
        mbedtls_ssl_conf_min_tls_version(&conf, MBEDTLS_SSL_VERSION_TLS1_2);
        mbedtls_ssl_conf_max_tls_version(&conf, MBEDTLS_SSL_VERSION_TLS1_2);
        r = mbedtls_ssl_setup(&ssl, &conf);
        if(r == 0)
            r = mbedtls_ssl_set_hostname(&ssl, host.toUtf8().constData());
        if(r != 0)
        {
            *why = "TLS: " + errText(r);
            return false;
        }
        mbedtls_ssl_set_bio(&ssl, this, bioSend, bioRecv, 0);
        QElapsedTimer t;
        t.start();
        for(;;)
        {
            r = mbedtls_ssl_handshake(&ssl);
            if(r == 0)
                return true;
            if(r != MBEDTLS_ERR_SSL_WANT_READ && r != MBEDTLS_ERR_SSL_WANT_WRITE)
            {
                *why = "TLS: " + errText(r);
                if(r == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED)
                {
                    char b[256];
                    mbedtls_x509_crt_verify_info(b, sizeof(b), "", mbedtls_ssl_get_verify_result(&ssl));
                    *why += " - " + QString::fromLatin1(b).trimmed();
                }
                return false;
            }
            if(t.elapsed() > ms)
            {
                *why = "TLS: no answer from " + host;
                return false;
            }
            s->waitForReadyRead(100);
        }
    }
    bool write(const QByteArray &d)
    {
        int off = 0;
        while(off < d.size())
        {
            const int r = mbedtls_ssl_write(&ssl, (const unsigned char *)d.constData() + off, (size_t)(d.size() - off));
            if(r > 0)
                off += r;
            else if(r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE)
                s->waitForBytesWritten(50);
            else
                return false;
        }
        return true;
    }
    // what is decrypted now (not waiting); false: the connection ended
    bool read(QByteArray &out)
    {
        unsigned char b[16384];
        for(;;)
        {
            const int r = mbedtls_ssl_read(&ssl, b, sizeof(b));
            if(r > 0)
            {
                out.append((const char *)b, r);
                continue;
            }
            if(r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE)
                return true;
            return false;
        }
    }
    ~TlsClient()
    {
        if(!inited)
            return;
        mbedtls_ssl_free(&ssl);
        mbedtls_ssl_config_free(&conf);
        mbedtls_x509_crt_free(&ca);
        mbedtls_ctr_drbg_free(&drbg);
        mbedtls_entropy_free(&ent);
    }
};
}
#endif

// permessage-deflate (RFC 7692), no context takeover: a message on its own, raw deflate whose
// last 4 bytes (00 00 FF FF of the sync flush) the sender left out
static bool inflateMessage(const QByteArray &in, QByteArray &out)
{
    QByteArray src = in;
    static const char tail[9] = { 0x00, 0x00, (char)0xFF, (char)0xFF, 0x01, 0x00, 0x00, (char)0xFF, (char)0xFF };
    src.append(tail, 9);                        // + an empty final block: the stream ends
    size_t n = 0;
    void *p = tinfl_decompress_mem_to_heap(src.constData(), (size_t)src.size(), &n, 0);
    if(!p)
        return false;
    out = QByteArray((const char *)p, (int)n);
    mz_free(p);
    return true;
}

// ---- libopus.dll (loaded at run time: the program starts without it) --------------------------

namespace {
typedef void *(*tDecCreate)(qint32 fs, int channels, int *error);
typedef int (*tDecode)(void *st, const unsigned char *data, qint32 len, float *pcm, int frameSize, int fec);
typedef void (*tDecDestroy)(void *st);
typedef const char *(*tVersion)();
typedef void *(*tEncCreate)(qint32 fs, int channels, int application, int *error);
typedef qint32 (*tEncode)(void *st, const float *pcm, int frameSize, unsigned char *data, qint32 maxBytes);
typedef void (*tEncDestroy)(void *st);
typedef int (*tEncCtl)(void *st, int request, ...);
struct OpusApi
{
    bool tried = false, ok = false;
    QString err;
    tDecCreate decCreate = 0;
    tDecode decode = 0;
    tDecDestroy decDestroy = 0;
    tVersion version = 0;
    tEncCreate encCreate = 0;
    tEncode encode = 0;
    tEncDestroy encDestroy = 0;
    tEncCtl encCtl = 0;
};
OpusApi g_opus;
QMutex g_opusMtx;

bool loadOpus()
{
    QMutexLocker l(&g_opusMtx);
    if(g_opus.tried)
        return g_opus.ok;
    g_opus.tried = true;
    static QLibrary lib("libopus");
    if(!lib.load())
    {
        g_opus.err = "libopus.dll not found (" + lib.errorString() + ")";
        return false;
    }
    g_opus.decCreate = (tDecCreate)lib.resolve("opus_decoder_create");
    g_opus.decode = (tDecode)lib.resolve("opus_decode_float");
    g_opus.decDestroy = (tDecDestroy)lib.resolve("opus_decoder_destroy");
    g_opus.version = (tVersion)lib.resolve("opus_get_version_string");
    g_opus.encCreate = (tEncCreate)lib.resolve("opus_encoder_create");
    g_opus.encode = (tEncode)lib.resolve("opus_encode_float");
    g_opus.encDestroy = (tEncDestroy)lib.resolve("opus_encoder_destroy");
    g_opus.encCtl = (tEncCtl)lib.resolve("opus_encoder_ctl");
    if(!g_opus.decCreate || !g_opus.decode || !g_opus.decDestroy || !g_opus.encCreate || !g_opus.encode ||
       !g_opus.encDestroy || !g_opus.encCtl)
    {
        g_opus.err = "libopus.dll is incomplete";
        return false;
    }
    g_opus.ok = true;
    qDebug() << "Remote:" << (g_opus.version ? g_opus.version() : "libopus") << "loaded";
    return true;
}
}

bool RemoteLink::opusAvailable(QString *err)
{
    const bool ok = loadOpus();
    if(!ok && err)
        *err = g_opus.err;
    return ok;
}

// ---- the link -----------------------------------------------------------------------------

RemoteLink::RemoteLink()
{
    // the 16 -> 48 kHz low pass: Kaiser windowed sinc, 7.5 kHz, 144 taps (as micron-server)
    const int T = 144;
    std::vector<double> h(T);
    auto i0 = [](double x) {
        double s = 1, t = 1, q = x * x / 4;
        for(int k = 1; k < 50; k++) { t *= q / ((double)k * k); s += t; if(t < s * 1e-17) break; }
        return s;
    };
    const double fc = 7500.0 / 48000.0, beta = 8.0, pi = 3.14159265358979323846;
    double sum = 0;
    for(int k = 0; k < T; k++)
    {
        const double x = k - (T - 1) / 2.0;
        const double s = x == 0 ? 2 * fc : std::sin(2 * pi * fc * x) / (pi * x);
        const double t = 2.0 * k / (T - 1) - 1.0;
        h[k] = s * i0(beta * std::sqrt(std::max(0.0, 1 - t * t))) / i0(beta);
        sum += h[k];
    }
    hp3.assign(T, 0.0);
    for(int k = 0; k < 3; k++)
        for(int j = 0; j < T / 3; j++)
            hp3[(size_t)k * (T / 3) + j] = 3.0 * h[(size_t)(2 - k + 3 * j)] / sum;
    ihist.assign(2 * (T / 3), 0.0f);
    hdec.assign(T, 0.0);
    for(int k = 0; k < T; k++)
        hdec[(size_t)k] = h[(size_t)k] / sum;
    dhist.assign(2 * T, 0.0f);
}

void RemoteLink::resetMic()
{
    std::fill(dhist.begin(), dhist.end(), 0.0f);
    dpos = dphase = 0;
    mic16.clear();
}

void RemoteLink::sendMic48(const float *x, int n)
{
    if(!enc || !connected)
        return;
    const int T = (int)hdec.size();
    for(int i = 0; i < n; i++)
    {
        dhist[(size_t)dpos] = dhist[(size_t)(dpos + T)] = x[i];
        dpos = (dpos + 1) % T;
        if(++dphase < 3)
            continue;
        dphase = 0;
        const float *p = &dhist[(size_t)dpos];
        double s = 0;
        for(int k = 0; k < T; k++)
            s += hdec[(size_t)k] * p[k];
        mic16.push_back((float)s);
    }
    while(mic16.size() >= 320)
    {
        unsigned char pkt[AUDIO_HDR + 1500];
        const qint32 bytes = g_opus.encode(enc, mic16.data(), 320, pkt + AUDIO_HDR, 1500);
        mic16.erase(mic16.begin(), mic16.begin() + 320);
        if(bytes <= 0)
            continue;
        pkt[0] = ST_TX_AUDIO;
        pkt[1] = CODEC_OPUS;
        qToLittleEndian<quint16>((quint16)micNo++, pkt + 2);
        const QByteArray f = frame(2, QByteArray((const char *)pkt, AUDIO_HDR + bytes));
        QMutexLocker l(&outMtx);
        outQueue += f;
    }
}

RemoteLink::~RemoteLink()
{
    disconnectNow();
}

void RemoteLink::interpolate(const float *in, int n, float *out)
{
    const int L = (int)hp3.size() / 3;
    int m = 0;
    for(int i = 0; i < n; i++)
    {
        ihist[(size_t)ipos] = ihist[(size_t)(ipos + L)] = in[i];
        ipos = (ipos + 1) % L;
        const float *p = &ihist[(size_t)ipos];
        for(int k = 0; k < 3; k++)
        {
            const double *hp = &hp3[(size_t)k * L];
            double s = 0;
            for(int j = 0; j < L; j++)
                s += hp[j] * p[j];
            out[m++] = (float)s;
        }
    }
}

bool RemoteLink::connectTo(const QString &h, int p, const QString &pass, QString *err, int timeoutMs)
{
    disconnectNow();
    if(!loadOpus())
    {
        *err = g_opus.err;
        return false;
    }
    host = h;
    port = p;
    password = pass;
    stopReq = false;
    readyFlag = false;
    gotReady = false;
    txOk = false;
    authState = 0;
    authSent = false;
    failReason.clear();
    while(readySem.tryAcquire())
        ;
    start(QThread::HighPriority);
    if(!readySem.tryAcquire(1, timeoutMs) || !readyFlag)
    {
        *err = failReason.isEmpty() ? QString("no answer from %1:%2").arg(h).arg(p) : failReason;
        disconnectNow();
        return false;
    }
    return true;
}

void RemoteLink::disconnectNow()
{
    stopReq = true;
    if(isRunning())
        wait(3000);
    connected = false;
}

void RemoteLink::send(const QString &commands0)
{
    QString commands = commands0;
    if(accessKind.load() == 2)
    {
        // a viewer: the radio stays as the controller set it (the server would refuse the rest)
        static const QStringList ok = { "start", "stop", "state", "defaults", "station", "micron_scope_view",
                                        "audio_codec", "ping", "auth" };
        QString keep;
        for(const QString &c : commands.split(';', Qt::SkipEmptyParts))
            if(ok.contains(c.section(':', 0, 0).trimmed().toLower()))
                keep += c + ";";
        commands = keep;
    }
    if(commands.isEmpty())
        return;
    const QByteArray f = frame(1, commands.toUtf8());
    QMutexLocker l(&outMtx);
    outQueue += f;
}

bool RemoteLink::httpsGet(const QString &host, const QString &path, QByteArray *body, QString *err, int timeoutMs)
{
#ifndef MICRON_TLS
    (void)host;
    (void)path;
    (void)body;
    (void)timeoutMs;
    *err = "this MicronSDR is built without TLS (mbedTLS)";
    return false;
#else
    QTcpSocket s;
    s.connectToHost(host, 443);
    if(!s.waitForConnected(timeoutMs))
    {
        *err = s.errorString();
        return false;
    }
    TlsClient t;
    if(!t.start(&s, host, err, timeoutMs))
        return false;
    const QByteArray req = "GET " + path.toUtf8() + " HTTP/1.1\r\nHost: " + host.toUtf8() +
                           "\r\nUser-Agent: MicronSDR\r\nConnection: close\r\n\r\n";
    if(!t.write(req))
    {
        *err = "send failed";
        return false;
    }
    QByteArray in;
    QElapsedTimer tm;
    tm.start();
    while(tm.elapsed() < timeoutMs)
    {
        s.waitForReadyRead(100);
        const bool alive = t.read(in);
        const int he = in.indexOf("\r\n\r\n");
        if(he >= 0)
        {
            // complete: the Content-Length bytes after the headers
            const QByteArray hdr = in.left(he).toLower();
            const int cl = hdr.indexOf("content-length:");
            if(cl >= 0)
            {
                const int e = hdr.indexOf("\r\n", cl);
                const int n = hdr.mid(cl + 15, e < 0 ? -1 : e - cl - 15).trimmed().toInt();
                if(in.size() - he - 4 >= n)
                    break;
            }
        }
        if(!alive || s.state() != QAbstractSocket::ConnectedState)
            break;
    }
    const int he = in.indexOf("\r\n\r\n");
    if(he < 0)
    {
        *err = "no answer from " + host;
        return false;
    }
    const QByteArray head = in.left(he);
    if(!head.startsWith("HTTP/1.1 200") && !head.startsWith("HTTP/1.0 200"))
    {
        *err = QString::fromUtf8(head.left(head.indexOf('\r')));
        return false;
    }
    QByteArray b = in.mid(he + 4);
    if(head.toLower().contains("transfer-encoding: chunked"))
    {
        QByteArray out;
        int pos = 0;
        for(;;)
        {
            const int e = b.indexOf("\r\n", pos);
            if(e < 0)
                break;
            bool ok = false;
            const int n = b.mid(pos, e - pos).trimmed().toInt(&ok, 16);
            if(!ok || n <= 0 || e + 2 + n > b.size())
                break;
            out += b.mid(e + 2, n);
            pos = e + 2 + n + 2;
        }
        b = out;
    }
    *body = b;
    return true;
#endif
}

QString RemoteLink::roleText() const
{
    const int k = accessKind.load();
    QString r = k == 1 ? "RX + TX" : k == 2 ? "watching (another user controls)" : "RX only";
    if(k != 2 && viewersN.load() > 0)
        r += QString(", %1 watching").arg(viewersN.load());
    QMutexLocker l(&infoMtx);
    if(!sessKind.isEmpty())
    {
        const qint64 left = sessSec < 0 ? -1 : qMax<qint64>(0, sessSec - (QDateTime::currentMSecsSinceEpoch() - sessAt) / 1000);
        auto fmt = [](qint64 s) { return s >= 60 ? QString("%1 min").arg((s + 59) / 60) : QString("%1 s").arg(s); };
        if(sessKind == "control")
            r += ", session " + fmt(left);
        else
            r += left < 0 ? QString(", queue #%1 (the owner controls)").arg(sessPos)
                          : QString(", your turn in %1 (#%2)").arg(fmt(left)).arg(sessPos);
    }
    return r;
}

QString RemoteLink::serverInfo() const
{
    QMutexLocker l(&infoMtx);
    return devInfo.isEmpty() ? srvInfo : srvInfo + ", " + devInfo;
}

QByteArray RemoteLink::frame(int opcode, const QByteArray &payload)
{
    QByteArray f;
    const int len = payload.size();
    f.append((char)(0x80 | opcode));
    if(len < 126)
        f.append((char)(0x80 | len));
    else if(len < 65536)
    {
        f.append((char)(0x80 | 126));
        f.append((char)(len >> 8));
        f.append((char)len);
    }
    else
    {
        f.append((char)(0x80 | 127));
        for(int i = 7; i >= 0; i--)
            f.append((char)((quint64)len >> (8 * i)));
    }
    const quint32 r = (quint32)QDateTime::currentMSecsSinceEpoch() * 2654435761u;
    const char mask[4] = { (char)(r >> 24), (char)(r >> 16), (char)(r >> 8), (char)r };
    f.append(mask, 4);
    for(int i = 0; i < len; i++)
        f.append(payload[i] ^ mask[i & 3]);
    return f;
}

void RemoteLink::run()
{
    QTcpSocket s;
#ifdef MICRON_TLS
    TlsClient tlsc;                     // wss://: TLS over s
#endif
    QString lostWhy;
    auto fail = [&](const QString &why) {
        if(failReason.isEmpty())        // the first reason (e.g. "wrong password", then the close)
            failReason = why;
        lostWhy = failReason;
    };
    int decErr = 0;
    dec = g_opus.decCreate(16000, 1, &decErr);
    // the microphone: the processed audio of the program (also the digital modes): 16 kbit/s,
    // OPUS_APPLICATION_AUDIO (2049), complexity 5, the in-band FEC
    enc = g_opus.encCreate(16000, 1, 2049, &decErr);
    if(enc)
    {
        g_opus.encCtl(enc, 4002, (qint32)TX_BITRATE);    // OPUS_SET_BITRATE
        g_opus.encCtl(enc, 4010, (qint32)5);        // OPUS_SET_COMPLEXITY
        g_opus.encCtl(enc, 4012, (qint32)1);        // OPUS_SET_INBAND_FEC
    }
    resetMic();
    std::fill(ihist.begin(), ihist.end(), 0.0f);
    ipos = 0;
    // the address: a host (the local network: ws://host:port/), or a URL - a station at the relay
    // (wss://micronsdr.com/N7DDC: TLS, its WebSocket at /N7DDC/ws)
    QString hostName = host, path = "/";
    bool tls = false;
    if(host.startsWith("wss://") || host.startsWith("ws://"))
    {
        tls = host.startsWith("wss://");
        const QString u = host.mid(tls ? 6 : 5);
        const int sl = u.indexOf('/');
        hostName = sl < 0 ? u : u.left(sl);
        path = sl < 0 ? QString("/") : u.mid(sl);
        if(!path.endsWith('/'))
            path += '/';
        if(path.endsWith("/ws/"))
            path.chop(1);
        else if(path != "/")
            path += "ws";
    }
    bool up = false;
#ifndef MICRON_TLS
    if(tls)
        fail("this MicronSDR is built without TLS (mbedTLS of micron-server, MicronSDR.pro): no wss://");
    else
#endif
    {
        s.connectToHost(hostName, (quint16)port);
        up = s.waitForConnected(tls ? 8000 : 3000);
        if(!up)
            fail(QString("%1:%2 - %3").arg(hostName).arg(port).arg(s.errorString()));
    }
#ifdef MICRON_TLS
    if(up && tls)
    {
        QString why;
        up = tlsc.start(&s, hostName, &why, 8000);
        if(!up)
            fail(why);
    }
#endif
    // the socket both ways: plain, or through TLS
    auto sockWrite = [&](const QByteArray &d) -> bool {
#ifdef MICRON_TLS
        if(tls)
            return tlsc.write(d);
#endif
        return s.write(d) == d.size();
    };
    auto sockRead = [&](int waitMs, QByteArray &out) -> bool {     // false: the connection ended
        s.waitForReadyRead(waitMs);
#ifdef MICRON_TLS
        if(tls)
            return tlsc.read(out);
#endif
        if(s.bytesAvailable())
            out += s.readAll();
        return true;
    };
    if(up)
    {
        s.setSocketOption(QAbstractSocket::LowDelayOption, 1);
        s.setReadBufferSize(0);
        QByteArray key;
        for(int i = 0; i < 16; i++)
            key.append((char)(QRandomGenerator::global()->generate() & 0xFF));
        const bool defPort = port == (tls ? 443 : 80);
        const QByteArray req = "GET " + path.toUtf8() + " HTTP/1.1\r\nHost: " + hostName.toUtf8() +
                               (defPort ? QByteArray() : ":" + QByteArray::number(port)) +
                               "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: " +
                               key.toBase64() + "\r\nSec-WebSocket-Version: 13\r\n"
                               "Sec-WebSocket-Extensions: permessage-deflate; client_no_context_takeover; "
                               "server_no_context_takeover\r\n\r\n";
        sockWrite(req);
        s.waitForBytesWritten(1000);
        QByteArray in;
        QElapsedTimer t;
        t.start();
        while(!in.contains("\r\n\r\n") && t.elapsed() < 3000 && !stopReq)
        {
            if(!sockRead(100, in) || s.state() != QAbstractSocket::ConnectedState)
                break;
        }
        const int he = in.indexOf("\r\n\r\n");
        if(he < 0 || !in.startsWith("HTTP/1.1 101"))
            fail(tls || path != "/" ? QString("%1%2: no station answered (%3)").arg(hostName).arg(path)
                                              .arg(QString::fromUtf8(in.left(in.indexOf('\r'))))
                                    : QString("%1:%2 is not a micron-server (no WebSocket answer)").arg(host).arg(port));
        else
        {
            // the server compresses its messages (we send ours as they are: allowed)
            deflate = in.left(he).toLower().contains("permessage-deflate");
            in.remove(0, he + 4);
            connected = true;
            qDebug().noquote() << "Remote: connected to" << host + ":" + QString::number(port);
            if(!password.isEmpty())
            {
                // the password at once: the master one gives the transmitter too (even when the
                // server lets everyone listen)
                send("auth:" + password + ";");
                authSent = true;
            }
            send("start;");
            QElapsedTimer rateT, pingT, rxT;
            rateT.start();
            pingT.start();
            rxT.start();
            qint64 rxBytes = 0, txBytes = 0;
            QByteArray frag;
            int fragOp = 0;
            bool fragZ = false;
            while(!stopReq)
            {
                {
                    QMutexLocker l(&outMtx);
                    if(!outQueue.isEmpty())
                    {
                        txBytes += outQueue.size();
                        sockWrite(outQueue);
                        outQueue.clear();
                    }
                }
                QByteArray d;
                const bool alive = sockRead(5, d);
                if(!d.isEmpty())
                {
                    rxBytes += d.size();
                    in += d;
                    rxT.restart();
                }
                if(!alive || s.state() != QAbstractSocket::ConnectedState)
                {
                    fail("the server closed the connection");
                    break;
                }
                if(rxT.elapsed() > 10000)
                {
                    fail("no data from the server for 10 s");
                    break;
                }
                // the frames received
                for(;;)
                {
                    if(in.size() < 2)
                        break;
                    const quint8 *p = (const quint8 *)in.constData();
                    const bool fin = p[0] & 0x80;
                    const bool rsv1 = p[0] & 0x40;      // permessage-deflate: compressed
                    const int op = p[0] & 15;
                    quint64 len = p[1] & 127;
                    int hl = 2;
                    if(len == 126)
                    {
                        if(in.size() < 4) break;
                        len = (quint64)p[2] << 8 | p[3];
                        hl = 4;
                    }
                    else if(len == 127)
                    {
                        if(in.size() < 10) break;
                        len = 0;
                        for(int i = 0; i < 8; i++)
                            len = len << 8 | p[2 + i];
                        hl = 10;
                    }
                    const int mk = (p[1] & 0x80) ? 4 : 0;
                    if((quint64)in.size() < hl + mk + len)
                        break;
                    QByteArray pl = in.mid(hl + mk, (int)len);
                    if(mk)
                        for(int i = 0; i < pl.size(); i++)
                            pl[i] = pl[i] ^ in[hl + (i & 3)];
                    in.remove(0, hl + mk + (int)len);
                    if(op == 9)                 // ping -> pong
                    {
                        const QByteArray f = frame(10, pl);
                        QMutexLocker l(&outMtx);
                        outQueue += f;
                        continue;
                    }
                    if(op == 10)
                        continue;
                    if(op == 8)
                    {
                        fail("closed by the server");
                        stopReq = true;
                        break;
                    }
                    bool z = rsv1;
                    if(op == 0 || !fin)
                    {
                        if(op != 0)
                        {
                            fragOp = op;
                            fragZ = rsv1;
                        }
                        frag += pl;
                        if(!fin)
                            continue;
                        pl = frag;
                        frag.clear();
                        z = fragZ;
                    }
                    if(z)
                    {
                        QByteArray plain;
                        if(!deflate || !inflateMessage(pl, plain))
                        {
                            fail("a compressed message of the server does not inflate");
                            stopReq = true;
                            break;
                        }
                        pl = plain;
                    }
                    const int mop = op == 0 ? fragOp : op;
                    if(mop == 1)
                        handleText(QString::fromUtf8(pl));
                    else if(mop == 2)
                        handleBinary(pl);
                }
                if(rateT.elapsed() >= 1000)
                {
                    const double sec = rateT.restart() / 1000.0;
                    rxBps = (int)(rxBytes / sec);
                    txBps = (int)(txBytes / sec);
                    rxBytes = txBytes = 0;
                }
                if(pingT.elapsed() >= 2000)
                {
                    pingT.restart();
                    send(QString("ping:%1;").arg(QDateTime::currentMSecsSinceEpoch()));
                }
            }
            // a clean end: the close frame
            if(s.state() == QAbstractSocket::ConnectedState)
            {
                sockWrite(frame(8, QByteArray("\x03\xe8", 2)));
                s.waitForBytesWritten(200);
            }
        }
    }
    s.abort();
    connected = false;
    if(dec)
    {
        g_opus.decDestroy(dec);
        dec = 0;
    }
    if(enc)
    {
        g_opus.encDestroy(enc);
        enc = 0;
    }
    const bool wasReady = readyFlag.load();
    if(!wasReady)
        readySem.release();             // connectTo: failed
    else if(!lostWhy.isEmpty() && onLost)
    {
        qWarning().noquote() << "Remote: connection lost:" << lostWhy;
        onLost(lostWhy);
    }
    qDebug().noquote() << "Remote: link ended" << (lostWhy.isEmpty() ? QString() : "(" + lostWhy + ")");
}

void RemoteLink::handleText(const QString &t)
{
    const QStringList cmds = t.split(';', Qt::SkipEmptyParts);
    for(const QString &c0 : cmds)
    {
        const QString c = c0.trimmed();
        if(c.isEmpty())
            continue;
        const int colon = c.indexOf(':');
        const QString name = (colon < 0 ? c : c.left(colon)).toLower();
        const QStringList args = colon < 0 ? QStringList() : c.mid(colon + 1).split(',');
        if(name == "pong")
        {
            const qint64 sent = args.value(0).toLongLong();
            if(sent > 0)
                rtt = (int)(QDateTime::currentMSecsSinceEpoch() - sent);
            continue;
        }
        if(name == "protocol" && args.value(1).toDouble() < 3.0)
        {
            failReason = QString("micron-server is too old (protocol %1, 3.0 needed): update it").arg(args.value(1));
            stopReq = true;
            continue;
        }
        if(name == "auth_required")
        {
            if(password.isEmpty())
            {
                failReason = "the server needs a password";
                stopReq = true;
            }
            else if(!authSent)
            {
                send("auth:" + password + ";");
                authSent = true;
            }
            continue;
        }
        if(name == "auth")
        {
            if(args.value(0) == "failed")
            {
                failReason = "wrong password";
                stopReq = true;
                continue;
            }
            authState = 1;
            txOk = args.value(1) == "full";
            accessKind = args.value(1) == "full" ? 1 : args.value(1) == "view" ? 2 : 0;
            checkReady();
        }
        if(name == "access")
        {
            txOk = args.value(0) == "full";
            const int k = args.value(0) == "full" ? 1 : args.value(0) == "view" ? 2 : 0;
            // a viewer now: the state of the radio again (it came before the access), to follow it
            if(accessKind.exchange(k) != 2 && k == 2)
                send("state;");
        }
        if(name == "viewers")
            viewersN = args.value(0).toInt();
        if(name == "session")
        {
            QMutexLocker l(&infoMtx);
            sessKind = args.value(0) == "off" ? QString() : args.value(0);
            sessSec = args.value(1).toInt();
            sessPos = args.value(2).toInt();
            sessAt = QDateTime::currentMSecsSinceEpoch();
        }
        if(name == "busy" || name == "relay")
        {
            // the station is full / not online at the relay / this address waits (wrong passwords)
            const QString text = c.mid(colon + 1);
            failReason = name == "relay" ? text.mid(text.indexOf(',') + 1) : text;
            stopReq = true;
            continue;
        }
        if(name == "server" || name == "device")
        {
            QMutexLocker l(&infoMtx);
            if(name == "server")
                srvInfo = "micron-server " + args.value(1);
            else
                devInfo = args.join(", ");
        }
        if(name == "ready")
        {
            gotReady = true;
            checkReady();
        }
        if(onCommand)
            onCommand(name, args);
    }
}

// connected: "ready" received, and the answer to the password (when one was given)
void RemoteLink::checkReady()
{
    if(!gotReady || (!password.isEmpty() && authState.load() == 0))
        return;
    if(!readyFlag.exchange(true))
        readySem.release();
}

void RemoteLink::handleBinary(const QByteArray &b)
{
    const int n = b.size();
    const quint8 *p = (const quint8 *)b.constData();
    if(n < AUDIO_HDR)
        return;
    if(p[0] == ST_RX_AUDIO && p[1] == CODEC_OPUS && dec)
    {
        float pcm[960], out[2880];
        const int k = g_opus.decode(dec, p + AUDIO_HDR, (qint32)(n - AUDIO_HDR), pcm, 960, 0);
        if(k > 0)
        {
            interpolate(pcm, k, out);
            if(onAudio48)
                onAudio48(out, 3 * k);
        }
    }
    else if(p[0] == ST_BAND_SCOPE && n >= SCOPE_HDR && (p[1] & SCOPE_VIEW) && onScope)
    {
        Scope sc;
        sc.lna = (p[1] & 2) != 0;
        static const int codes[4] = { 192, 48, 24, 12 };
        sc.n = codes[(p[1] >> 4) & 3];
        sc.att = p[2];
        sc.rate = p[3];
        sc.points = qFromLittleEndian<quint16>(p + 6);
        sc.floorU = qFromLittleEndian<quint16>(p + 8);
        sc.periodMs = qFromLittleEndian<quint16>(p + 10);
        sc.centre = qFromLittleEndian<qint64>(p + 12);
        double left;
        float step;
        std::memcpy(&left, p + 20, 8);          // little endian: as on x86 / ARM
        std::memcpy(&step, p + 28, 4);
        sc.left = left;
        sc.step = step;
        sc.v = p + SCOPE_HDR;
        if(sc.points >= 2 && sc.step > 0 && n >= SCOPE_HDR + sc.points)
            onScope(sc);
    }
    else if(p[0] == ST_WB && onWb)
    {
        Wb w;
        if(parseWb(b, &w))
            onWb(b);
    }
}

// v398: the WB frame (PROTOCOL.md "WB"), little endian: type, flags (1: the BPF bypass on), frame
// number u16, points u16, rows u8, 0, floor f32 (dB), left Hz f64, Hz per point f32, FFT size u16,
// parts u16, the last sweep ms u32; then the codes
bool RemoteLink::parseWb(const QByteArray &b, Wb *w)
{
    const int n = b.size();
    const quint8 *p = (const quint8 *)b.constData();
    if(n < WB_HDR || p[0] != ST_WB)
        return false;
    w->bypass = (p[1] & 1) != 0;
    w->seq = qFromLittleEndian<quint16>(p + 2);
    w->points = qFromLittleEndian<quint16>(p + 4);
    w->rows = p[6];
    float fl, step;
    double left;
    std::memcpy(&fl, p + 8, 4);
    std::memcpy(&left, p + 12, 8);
    std::memcpy(&step, p + 20, 4);
    w->floorDb = fl;
    w->left = left;
    w->step = step;
    w->fft = qFromLittleEndian<quint16>(p + 24);
    w->parts = qFromLittleEndian<quint16>(p + 26);
    w->passMs = (int)qFromLittleEndian<quint32>(p + 28);
    w->v = p + WB_HDR;
    return w->points >= 2 && w->step > 0 && std::isfinite(w->floorDb) && std::isfinite(w->left)
        && n >= WB_HDR + w->points;
}
