// PureSignal for Micron-TRX: see PsUnit.h
#include "PsUnit.h"
#include "SdrPlugin/SdrPlugin.h"
#include "DspUnit.h"
#include "TxChain.h"
#include <QDebug>
#include <QElapsedTimer>
#include <QDateTime>
#include <QFile>
#include <cmath>
#include <algorithm>

typedef MicronTrx::PsRec Rec;

PsUnit::PsUnit(SdrPlugin *s, DspUnit *tx, QObject *parent)
    : QThread(parent), sdr(s), dsp(tx)
{
    st = Status();
    st.state = ST_OFF;
    st.residualDb = 0.0;
    st.peakDb = -200.0f;
    makeSinc();
    start(QThread::LowPriority);
}

PsUnit::~PsUnit()
{
    quit = true;
    wait(3000);
}

bool PsUnit::available() const
{
    TxChain *t = dsp->txChain();
    return t && t->psAvailable();
}

void PsUnit::setEnabled(bool on)
{
    if(en.exchange(on) != on)
    {
        ctrlDirty = true;
        qDebug() << "PureSignal:" << (on ? "on" : "off");
    }
    sdr->setPsArmed(on && txOn.load() && !cwOn.load());
}

void PsUnit::setTransmitting(bool tx, bool cw)
{
    txOn = tx;
    cwOn = cw;
    sdr->setPsArmed(en.load() && tx && !cw);
}

void PsUnit::resetCorrection()
{
    resetReq = true;
}

void PsUnit::searchDelay()
{
    searchReq = true;
}

void PsUnit::setDelay(double d, bool searched, int conj)
{
    dly = std::min(33.0, std::max(27.0, d));
    dlyOk = searched;
    cj = (conj == 0 || conj == 1) ? conj : -1;
}

void PsUnit::setMode(int m)
{
    md = (m == MODE_SINGLE) ? MODE_SINGLE : MODE_AUTO;
    ctrlDirty = true;
}

void PsUnit::saveCorrection(const QString &file)
{
    std::lock_guard<std::mutex> l(fileMx);
    saveFile = file;
}

void PsUnit::restoreCorrection(const QString &file)
{
    std::lock_guard<std::mutex> l(fileMx);
    restoreFile = file;
}

TxChain *PsUnit::chain() const
{
    TxChain *t = dsp->txChain();
    return (t && t->psAvailable()) ? t : 0;
}

void PsUnit::wdspInfo(int *info16)
{
    TxChain *t = chain();
    if(t)
        t->psInfo(info16);
    else
        for(int i = 0; i < 16; i++)
            info16[i] = 0;
}

// the PS thread: aligned pairs of one packet (packet stamp n) into the spectrum ring; a gap in
// the packets starts it again (the spectrum needs a continuous signal)
void PsUnit::specPush(qint64 n, const double *tx, const double *rx, int k)
{
    std::lock_guard<std::mutex> l(specMx);
    if(specTx.empty())
    {
        specTx.assign(2 * SPEC_N, 0.0f);
        specRx.assign(2 * SPEC_N, 0.0f);
    }
    if(specPrevN < 0 || n != specPrevN + Rec::NY || k != Rec::NY)
        specFill = 0;
    specPrevN = (k == Rec::NY) ? n : -1;
    for(int j = 0; j < k; j++)
    {
        const unsigned w = specWr % SPEC_N;
        specTx[2 * w] = (float)tx[2 * j];
        specTx[2 * w + 1] = (float)tx[2 * j + 1];
        specRx[2 * w] = (float)rx[2 * j];
        specRx[2 * w + 1] = (float)rx[2 * j + 1];
        specWr++;
        if(specFill < SPEC_N)
            specFill++;
    }
    specMs = QDateTime::currentMSecsSinceEpoch();
}

bool PsUnit::spectrumPairs(std::vector<float> &tx, std::vector<float> &rx, double &ageMs)
{
    std::lock_guard<std::mutex> l(specMx);
    if(specFill < SPEC_N)
        return false;
    tx.resize(2 * SPEC_N);
    rx.resize(2 * SPEC_N);
    for(unsigned i = 0; i < SPEC_N; i++)
    {
        const unsigned s = (specWr + i) % SPEC_N;     // the oldest first
        tx[2 * i] = specTx[2 * s];
        tx[2 * i + 1] = specTx[2 * s + 1];
        rx[2 * i] = specRx[2 * s];
        rx[2 * i + 1] = specRx[2 * s + 1];
    }
    ageMs = (double)(QDateTime::currentMSecsSinceEpoch() - specMs);
    return true;
}

void PsUnit::setHwPeak(double p)
{
    hwPk = std::min(1.2, std::max(0.1, p));
    ctrlDirty = true;
}

PsUnit::Status PsUnit::status()
{
    std::lock_guard<std::mutex> l(stMx);
    return st;
}

// the 32-tap Blackman-windowed sinc (cut-off 0.45 fs: the TX signal is oversampled) at PHASES + 1
// fractional positions; each phase normalized to the gain 1
void PsUnit::makeSinc()
{
    sincTab.assign((PHASES + 1) * TAPS, 0.0f);
    const double fc = 0.45, half = TAPS / 2;
    for(int p = 0; p <= PHASES; p++)
    {
        const double fr = (double)p / PHASES;
        double sum = 0.0;
        double h[TAPS];
        for(int m = 0; m < TAPS; m++)
        {
            const double dist = (m - (half - 1)) - fr;      // taps i0-15 .. i0+16
            const double a = 2.0 * fc * dist;
            const double sinc = fabs(a) < 1e-12 ? 1.0 : sin(M_PI * a) / (M_PI * a);
            const double u = (dist + half) / (2.0 * half);  // 0 .. 1 over the window
            const double w = (u <= 0.0 || u >= 1.0) ? 0.0
                           : 0.42 - 0.5 * cos(2.0 * M_PI * u) + 0.08 * cos(4.0 * M_PI * u);
            h[m] = 2.0 * fc * sinc * w;
            sum += h[m];
        }
        for(int m = 0; m < TAPS; m++)
            sincTab[p * TAPS + m] = (float)(h[m] / sum);
    }
}

// x: interleaved I, Q of Rec::XLEN samples; t: the position (index into x, fractional)
bool PsUnit::interp(const float *x, double t, double &re, double &im) const
{
    int i0 = (int)floor(t);
    int p = (int)lround((t - i0) * PHASES);
    if(p >= PHASES)
    {
        p = 0;
        i0++;
    }
    const int first = i0 - (TAPS / 2 - 1);
    if(first < 0 || first + TAPS > Rec::XLEN)
        return false;
    const float *h = &sincTab[p * TAPS];
    const float *s = x + 2 * first;
    double a = 0.0, b = 0.0;
    for(int m = 0; m < TAPS; m++)
    {
        a += h[m] * s[2 * m];
        b += h[m] * s[2 * m + 1];
    }
    re = a;
    im = b;
    return true;
}

// the residual of the linear part: y against G x(tau) for the pairs with |x| between 2 % and
// 50 % of the largest one (the PA is nearly linear there), dB; gainOut: |G|
double PsUnit::residual(const std::vector<Rec> &recs, double d, int conj, double *gainOut) const
{
    std::vector<double> xr, xi, yr, yi;
    xr.reserve(recs.size() * Rec::NY);
    xi.reserve(recs.size() * Rec::NY);
    yr.reserve(recs.size() * Rec::NY);
    yi.reserve(recs.size() * Rec::NY);
    double amax = 0.0;
    for(const Rec &r : recs)
        for(int j = 0; j < Rec::NY; j++)
        {
            double a, b;
            if(!interp(r.x, Rec::XPRE + j + r.ph - d, a, b))
                continue;
            xr.push_back(a);
            xi.push_back(b);
            yr.push_back(r.y[2 * j]);
            yi.push_back(conj ? -r.y[2 * j + 1] : r.y[2 * j + 1]);
            amax = std::max(amax, a * a + b * b);
        }
    amax = sqrt(amax);
    double sxyR = 0, sxyI = 0, sxx = 0;
    std::vector<char> use(xr.size(), 0);
    for(size_t i = 0; i < xr.size(); i++)
    {
        const double m = sqrt(xr[i] * xr[i] + xi[i] * xi[i]);
        if(m < 0.02 * amax || m > 0.5 * amax)
            continue;
        use[i] = 1;
        // y x*
        sxyR += yr[i] * xr[i] + yi[i] * xi[i];
        sxyI += yi[i] * xr[i] - yr[i] * xi[i];
        sxx += xr[i] * xr[i] + xi[i] * xi[i];
    }
    if(sxx <= 0.0)
        return 0.0;
    const double gR = sxyR / sxx, gI = sxyI / sxx;
    double err = 0, ref = 0;
    for(size_t i = 0; i < xr.size(); i++)
    {
        if(!use[i])
            continue;
        const double eR = yr[i] - (gR * xr[i] - gI * xi[i]);
        const double eI = yi[i] - (gR * xi[i] + gI * xr[i]);
        err += eR * eR + eI * eI;
        ref += yr[i] * yr[i] + yi[i] * yi[i];
    }
    if(gainOut)
        *gainOut = sqrt(gR * gR + gI * gI);
    return ref > 0.0 ? 10.0 * log10(std::max(err / ref, 1e-12)) : 0.0;
}

// the IQ convention (conj) and the delay D from a block of packets; false: not found (why)
bool PsUnit::search(const std::vector<Rec> &recs, QString &why)
{
    const double d0 = dly.load();
    double g0 = 0, g1 = 0;
    const double r0 = residual(recs, d0, 0, &g0), r1 = residual(recs, d0, 1, &g1);
    const int c = (r1 < r0) ? 1 : 0;
    const double rc = std::min(r0, r1);
    if(rc > -10.0)
    {
        why = QString("no correlation with the sent signal (residual %1 / %2 dB): no feedback at the TX frequency?")
                  .arg(r0, 0, 'f', 1).arg(r1, 0, 'f', 1);
        return false;
    }
    if(cj.load() != c)
    {
        cj = c;
        qDebug().noquote() << QString("PureSignal: the feedback is %1 (residual %2 dB, the other %3 dB)")
                              .arg(c ? "conjugated" : "as sent").arg(rc, 0, 'f', 1).arg(std::max(r0, r1), 0, 'f', 1);
    }
    // the envelope must change, else the delay is only a phase (taken by G)
    double s = 0, s2 = 0;
    int n = 0;
    for(const Rec &r : recs)
        for(int j = 0; j < Rec::NY; j += 4)
        {
            double a, b;
            if(!interp(r.x, Rec::XPRE + j + r.ph - d0, a, b))
                continue;
            const double m = sqrt(a * a + b * b);
            s += m;
            s2 += m * m;
            n++;
        }
    const double mean = n ? s / n : 0.0;
    const double sd = n ? sqrt(std::max(0.0, s2 / n - mean * mean)) : 0.0;
    if(mean <= 0.0 || sd / mean < 0.08)
    {
        why = "the envelope is constant (a single tone): the delay needs 2 TONE or speech";
        {
            std::lock_guard<std::mutex> l(stMx);
            st.residualDb = rc;
        }
        return false;
    }
    // coarse 20 .. 40, then 0.01 around the best
    double best = d0, bestR = 1e9;
    for(double d = 20.0; d <= 40.001; d += 0.5)
    {
        const double r = residual(recs, d, c, 0);
        if(r < bestR)
        {
            bestR = r;
            best = d;
        }
    }
    const double lo = best - 0.6, hi = best + 0.6;
    for(double d = lo; d <= hi + 1e-9; d += 0.01)
    {
        const double r = residual(recs, d, c, 0);
        if(r < bestR)
        {
            bestR = r;
            best = d;
        }
    }
    dly = best;
    dlyOk = true;
    {
        std::lock_guard<std::mutex> l(stMx);
        st.residualDb = bestR;
    }
    qDebug().noquote() << QString("PureSignal: delay D = %1 TX samples (%2 us), residual %3 dB (expected about 30.08 .. 30.11)")
                          .arg(best, 0, 'f', 2).arg(best / 0.048, 0, 'f', 1).arg(bestR, 0, 'f', 1)
                       << (best < 29.9 || best > 30.3 ? "- OUTSIDE 30.0 .. 30.2: check the stamps" : "");
    emit delayFound(best, c);
    return true;
}

void PsUnit::run()
{
    Rec r;
    std::vector<Rec> srch;
    srch.reserve(64);
    double tx[2 * Rec::NY], rx[2 * Rec::NY];
    bool moxSent = false, wasTx = false, lowWarned = false;
    double maxX = 0.0;
    qint64 steadyMs = 0;
    QElapsedTimer clk;
    clk.start();
    qint64 lastStat = 0, lastFeedMs = 0, lastWhyMs = -100000;
    QString lastWhy;
    int used = 0, skipped = 0, clip = 0;
    while(!quit.load())
    {
        msleep(4);
        TxChain *t = dsp->txChain();
        const bool lib = t && t->psAvailable();
        const qint64 now = clk.elapsed();
        if(lib && ctrlDirty.exchange(false))
        {
            if(en.load())
            {
                t->psSetup();
                t->psSetHwPeak(hwPk.load());
                if(md.load() == MODE_SINGLE)
                    t->psControl(0, 1, 0, 0);       // one calculation, then kept
                else
                    t->psControl(0, 0, 1, 0);       // automatic: collect, calculate, apply, repeat
            }
            else
                t->psControl(1, 0, 0, 0);           // reset: the correction off
        }
        if(lib && resetReq.exchange(false) && en.load())
        {
            if(md.load() == MODE_SINGLE)
                t->psControl(1, 1, 0, 0);           // the correction dropped, one calculation again
            else
                t->psControl(1, 0, 1, 0);           // the correction dropped, automatic again
            qDebug() << "PureSignal: the correction reset";
        }
        if(lib)
        {
            // the correction to / from a file
            QString sv, rs;
            {
                std::lock_guard<std::mutex> l(fileMx);
                sv.swap(saveFile);
                rs.swap(restoreFile);
            }
            if(!sv.isEmpty())
            {
                t->psSave(QFile::encodeName(sv).constData());
                qDebug().noquote() << "PureSignal: the correction saved to" << sv;
            }
            if(!rs.isEmpty())
            {
                if(QFile::exists(rs))
                {
                    t->psRestore(QFile::encodeName(rs).constData());
                    qDebug().noquote() << "PureSignal: the correction loaded from" << rs << "(kept fixed)";
                }
                else
                    qDebug().noquote() << "PureSignal: no saved correction" << rs;
            }
        }
        const bool active = en.load() && txOn.load() && !cwOn.load() && lib;
        if(!active)
        {
            while(sdr->psPop(r))
                ;
            if(moxSent && t)
            {
                t->psMox(false);
                moxSent = false;
            }
            if(wasTx)
            {
                wasTx = false;
                maxX = 0.0;
                steadyMs = 0;
                lastFeedMs = 0;
                lowWarned = false;
            }
            srch.clear();
        }
        else
        {
            wasTx = true;
            bool any = false;
            while(sdr->psPop(r))
            {
                any = true;
                used++;
                const bool need = cj.load() < 0 || !dlyOk.load() || searchReq.load();
                if(need)
                {
                    srch.push_back(r);
                    if(srch.size() >= 48)
                    {
                        QString why;
                        if(search(srch, why))
                            searchReq = false;
                        else if(why != lastWhy || now - lastWhyMs > 10000)
                        {
                            qDebug().noquote() << "PureSignal:" << why;
                            lastWhy = why;
                            lastWhyMs = now;
                        }
                        srch.clear();
                    }
                    if(cj.load() < 0)
                        continue;               // not fed before the IQ convention is known
                }
                const double d = dly.load();
                const bool c = cj.load() == 1;
                int k = 0;
                for(int j = 0; j < Rec::NY; j++)
                {
                    double a, b;
                    if(!interp(r.x, Rec::XPRE + j + r.ph - d, a, b))
                        continue;
                    tx[2 * k] = a;
                    tx[2 * k + 1] = b;
                    rx[2 * k] = r.y[2 * j];
                    rx[2 * k + 1] = c ? -r.y[2 * j + 1] : r.y[2 * j + 1];
                    maxX = std::max(maxX, sqrt(a * a + b * b));
                    k++;
                }
                if(k == 0)
                    continue;
                if(!moxSent)
                {
                    t->psMox(true);
                    moxSent = true;
                }
                t->psFeed(k, tx, rx);
                specPush(r.n, tx, rx, k);
                txPk = maxX;
            }
            if(any)
            {
                if(lastFeedMs)
                    steadyMs += std::min<qint64>(100, now - lastFeedMs);
                lastFeedMs = now;
            }
            // calcc needs the top amplitude bins (|x| >= 0.94 of the HW peak = full scale): tell
            // when the transmission does not reach them
            if(steadyMs >= 3000 && !lowWarned && maxX < 0.85)
            {
                lowWarned = true;
                qDebug().noquote() << QString("PureSignal: the TX peak is %1 dBFS - the correction needs about 0 dBFS "
                                              "(more microphone / Mic In gain; the drive does not matter)")
                                      .arg(20.0 * log10(std::max(maxX, 1e-6)), 0, 'f', 1);
            }
        }
        if(now - lastStat >= 250)
        {
            lastStat = now;
            const MicronTrx::PsStat ps = sdr->psStat();
            skipped += ps.skipped;
            clip += ps.clip;
            int info[16] = { 0 };
            if(lib)
                t->psInfo(info);
            std::lock_guard<std::mutex> l(stMx);
            st.fbLevel = info[4];
            st.correcting = info[14] != 0;
            st.wdspState = info[15];
            st.peakDb = ps.peakDb;
            st.att = ps.att;
            st.used = used;
            st.skipped = skipped;
            st.clip = clip;
            used = skipped = clip = 0;
            if(!en.load())
                st.state = ST_OFF;
            else if(!lib)
                st.state = ST_NOLIB;
            else if(txOn.load() && cwOn.load())
                st.state = ST_CW;
            else if(!txOn.load())
                st.state = ST_IDLE;
            else if(!ps.steady)
                st.state = st.correcting ? ST_CORRECTING : ST_COLLECT;
            else if(st.used == 0 || ps.peakDb < -60.0f)
                st.state = ST_NOFEEDBACK;
            else if(cj.load() < 0 || !dlyOk.load() || searchReq.load())
                st.state = ST_SEARCH;
            else
                st.state = st.correcting ? ST_CORRECTING : ST_COLLECT;
        }
    }
}
