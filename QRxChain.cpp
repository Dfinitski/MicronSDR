/*
 * QRxChain - receiver DSP in the manner of QUISK. See QRxChain.h.
 * This file is part of MicronSDR, a modified version of ExpertSDR (GPL v3 or later).
 * The filter tables kFilt48dec24Coefs, kAudio24p4Coefs and the HB45 half band filter are from
 * QUISK (filters.h, filter.c) by James C. Ahlstrom, N2ADR (GPL v2 or later).
 */
#include "QRxChain.h"
#include "HeapCheck.h"
#include "DfnrFilter.h"
#include <cmath>
#include <algorithm>
#include <chrono>
#ifdef QRX_DEBUG
#include <cstdio>
#endif

static const double kPi = 3.14159265358979323846;

// QUISK filters.h: quiskFilt48dec24Coefs (decimation 48 -> 24 kHz, used at 24 -> 12 and
// 12 -> 6 kHz) and quiskAudio24p4Coefs (interpolation to 24 kHz, used 6 -> 12 and 12 -> 24)
static const double kFilt48dec24Coefs[98] = {
    0.000036864882767612, 0.000009858596392836, -0.000330770380800406, -0.001009174072411182,
    -0.001404963853116591, -0.000770236458542885, 0.000523955998497470, 0.000947009978368078,
    -0.000170647420729277, -0.001215337186275615, -0.000339882761263432, 0.001380697691347411,
    0.001052816245779061, -0.001289457483737270, -0.001905995022750999, 0.000806360758757266,
    0.002752294066736399, 0.000151371304906695, -0.003382080182092562, -0.001586160863198252,
    0.003550356871637037, 0.003397108074666923, -0.003014198882506884, -0.005368247151920206,
    0.001578030229641401, 0.007172700113962798, 0.000859017219495951, -0.008394441438252027,
    -0.004260927420042382, 0.008565389049746911, 0.008423570232799422, -0.007213182430375741,
    -0.012960608818773384, 0.003906137602881253, 0.017299646590834120, 0.001710647317106962,
    -0.020687435471124054, -0.009911496013769150, 0.022192116474879110, 0.020997544995749250,
    -0.020577450597980520, -0.035567363858049900, 0.013892294138831605, 0.055472458661532512,
    0.002296277239682308, -0.087929779622300100, -0.045452533452794319, 0.182125569604839360,
    0.410917417297433360, 0.410917417297433360, 0.182125569604839360, -0.045452533452794319,
    -0.087929779622300100, 0.002296277239682308, 0.055472458661532512, 0.013892294138831605,
    -0.035567363858049900, -0.020577450597980520, 0.020997544995749250, 0.022192116474879110,
    -0.009911496013769150, -0.020687435471124054, 0.001710647317106962, 0.017299646590834120,
    0.003906137602881253, -0.012960608818773384, -0.007213182430375741, 0.008423570232799422,
    0.008565389049746911, -0.004260927420042382, -0.008394441438252027, 0.000859017219495951,
    0.007172700113962798, 0.001578030229641401, -0.005368247151920206, -0.003014198882506884,
    0.003397108074666923, 0.003550356871637037, -0.001586160863198252, -0.003382080182092562,
    0.000151371304906695, 0.002752294066736399, 0.000806360758757266, -0.001905995022750999,
    -0.001289457483737270, 0.001052816245779061, 0.001380697691347411, -0.000339882761263432,
    -0.001215337186275615, -0.000170647420729277, 0.000947009978368078, 0.000523955998497470,
    -0.000770236458542885, -0.001404963853116591, -0.001009174072411182, -0.000330770380800406,
    0.000009858596392836, 0.000036864882767612,
};

static const double kAudio24p4Coefs[50] = {
    0.000157528548309112, 0.000724067233656635, 0.001494063979696902, 0.001415398667382404,
    -0.000379600362177000, -0.002568955219195720, -0.001955131144563022, 0.002290648015950155,
    0.005318866809894723, 0.001269605748864858, -0.007123779005412860, -0.008160775426007658,
    0.003744714029953210, 0.015299947817479908, 0.007159589230094381, -0.016608567214549036,
    -0.024058672575662729, 0.004961464480378132, 0.040021693556365548, 0.025370838603802327,
    -0.042357473426880975, -0.080147218603820458, 0.005640775946851126, 0.201560113392096980,
    0.369146036302117400, 0.369146036302117400, 0.201560113392096980, 0.005640775946851126,
    -0.080147218603820458, -0.042357473426880975, 0.025370838603802327, 0.040021693556365548,
    0.004961464480378132, -0.024058672575662729, -0.016608567214549036, 0.007159589230094381,
    0.015299947817479908, 0.003744714029953210, -0.008160775426007658, -0.007123779005412860,
    0.001269605748864858, 0.005318866809894723, 0.002290648015950155, -0.001955131144563022,
    -0.002568955219195720, -0.000379600362177000, 0.001415398667382404, 0.001494063979696902,
    0.000724067233656635, 0.000157528548309112,
};

// ============================================================================================
// Parks-McClellan
// ============================================================================================

bool QRxChain::remezLowpass(int N, double fPass, double fStop, double wStop,
                         std::vector<double> &h, double &dev)
{
    if(N < 3 || !(N & 1) || fPass <= 0.0 || fStop <= fPass || fStop >= 0.5)
        return false;
    const int M = (N - 1) / 2;          // degree of the cosine polynomial
    const int R = M + 2;                // number of the extremal frequencies
    // dense grid
    const int density = 16;
    double step = 0.5 / (double)(density * (M + 1));
    std::vector<double> gf, gx, gd, gw;
    auto addBand = [&](double f0, double f1, double d, double w) {
        int n = (int)std::ceil((f1 - f0) / step);
        if(n < 1) n = 1;
        for(int i = 0; i <= n; i++)
        {
            double f = f0 + (f1 - f0) * (double)i / (double)n;
            gf.push_back(f);
            gx.push_back(std::cos(2.0 * kPi * f));
            gd.push_back(d);
            gw.push_back(w);
        }
    };
    addBand(0.0, fPass, 1.0, 1.0);
    addBand(fStop, 0.5, 0.0, wStop);
    const int G = (int)gf.size();
    if(G < R + 2)
        return false;
    // initial extremals: the alternation points of the error of a Kaiser window design of the
    // same length (a far better start than an even spread for long filters); else even spread
    std::vector<int> ext;
    {
        const double fc = 0.5 * (fPass + fStop), beta = 10.06;
        auto bessel0 = [](double x) {
            double s = 1.0, t = 1.0;
            for(int k = 1; k < 60; k++) { t *= (x / (2.0 * k)) * (x / (2.0 * k)); s += t; if(t < 1e-17 * s) break; }
            return s;
        };
        std::vector<double> a(M + 1);      // cosine coefficients: A(f) = sum a[m] cos(2 pi m f)
        double i0b = bessel0(beta);
        for(int m = 0; m <= M; m++)
        {
            double r = (double)m / (double)M;
            double w = bessel0(beta * std::sqrt(std::max(0.0, 1.0 - r * r))) / i0b;
            double s = (m == 0) ? 2.0 * fc : std::sin(2.0 * kPi * fc * m) / (kPi * m);
            a[m] = (m == 0 ? 1.0 : 2.0) * s * w;
        }
        std::vector<double> e0(G);
        for(int i = 0; i < G; i++)
        {
            // Chebyshev recurrence: cos(m t) = T_m(x)
            double x = gx[i], t0 = 1.0, t1 = x, A = a[0] + (M >= 1 ? a[1] * x : 0.0);
            for(int m = 2; m <= M; m++) { double t2 = 2.0 * x * t1 - t0; A += a[m] * t2; t0 = t1; t1 = t2; }
            e0[i] = gw[i] * (gd[i] - A);
        }
        std::vector<int> alt;
        for(int i = 0; i < G; i++)
        {
            double e = e0[i];
            bool left = (i == 0) || (gf[i] - gf[i - 1] > 1.5 * step) || (e > 0 ? e >= e0[i - 1] : e <= e0[i - 1]);
            bool right = (i == G - 1) || (gf[i + 1] - gf[i] > 1.5 * step) || (e > 0 ? e > e0[i + 1] : e < e0[i + 1]);
            if(!(left && right)) continue;
            if(!alt.empty() && ((e > 0) == (e0[alt.back()] > 0)))
            { if(std::fabs(e) > std::fabs(e0[alt.back()])) alt.back() = i; }
            else alt.push_back(i);
        }
        if((int)alt.size() >= R)
        {
            while((int)alt.size() > R)
            {
                if(((int)alt.size() - R) & 1)
                {
                    if(std::fabs(e0[alt.front()]) < std::fabs(e0[alt.back()])) alt.erase(alt.begin());
                    else alt.pop_back();
                }
                else
                {
                    // remove the adjacent pair with the smallest error
                    int best = 0; double bv = 1e300;
                    for(int k = 0; k + 1 < (int)alt.size(); k++)
                    {
                        double v = std::max(std::fabs(e0[alt[k]]), std::fabs(e0[alt[k + 1]]));
                        if(v < bv) { bv = v; best = k; }
                    }
                    alt.erase(alt.begin() + best, alt.begin() + best + 2);
                }
            }
            ext = alt;
        }
        else
        {
            ext.resize(R);
            for(int k = 0; k < R; k++)
                ext[k] = (int)((double)k * (double)(G - 1) / (double)(R - 1) + 0.5);
        }
    }

    std::vector<double> xk(R), lw(R), sg(R), ck(R), bw(R), err(G);
    double delta = 0.0;
    bool converged = false;
    for(int iter = 0; iter < 60; iter++)
    {
        for(int k = 0; k < R; k++)
            xk[k] = gx[ext[k]];
        // barycentric weights over all R points: 1 / prod (x_k - x_j), kept as log|.| and sign
        for(int k = 0; k < R; k++)
        {
            double l = 0.0, s = 1.0;
            for(int j = 0; j < R; j++)
            {
                if(j == k) continue;
                double d = 2.0 * (xk[k] - xk[j]);
                if(d < 0) { s = -s; d = -d; }
                l += std::log(d > 1e-300 ? d : 1e-300);
            }
            lw[k] = -l; sg[k] = s;
        }
        double lmax = *std::max_element(lw.begin(), lw.end());
        double num = 0.0, den = 0.0;
        for(int k = 0; k < R; k++)
        {
            double g = sg[k] * std::exp(lw[k] - lmax);
            num += g * gd[ext[k]];
            den += g * ((k & 1) ? -1.0 : 1.0) / gw[ext[k]];
        }
        delta = num / den;
        for(int k = 0; k < R; k++)
            ck[k] = gd[ext[k]] - ((k & 1) ? -1.0 : 1.0) * delta / gw[ext[k]];
        // barycentric weights over the first R-1 points (interpolation of A)
        for(int k = 0; k < R - 1; k++)
        {
            double l = 0.0, s = 1.0;
            for(int j = 0; j < R - 1; j++)
            {
                if(j == k) continue;
                double d = 2.0 * (xk[k] - xk[j]);
                if(d < 0) { s = -s; d = -d; }
                l += std::log(d > 1e-300 ? d : 1e-300);
            }
            lw[k] = -l; sg[k] = s;
        }
        lmax = -1e300;
        for(int k = 0; k < R - 1; k++) lmax = std::max(lmax, lw[k]);
        for(int k = 0; k < R - 1; k++) bw[k] = sg[k] * std::exp(lw[k] - lmax);
        // error on the grid
        for(int i = 0; i < G; i++)
        {
            double x = gx[i], n = 0.0, d = 0.0, a = 0.0;
            bool hit = false;
            for(int k = 0; k < R - 1; k++)
            {
                double t = x - xk[k];
                if(std::fabs(t) < 1e-14) { a = ck[k]; hit = true; break; }
                t = bw[k] / t;
                n += t * ck[k];
                d += t;
            }
            if(!hit) a = n / d;
            err[i] = gw[i] * (gd[i] - a);
        }
        // new extremals: local extrema of the error, alternating in sign
        std::vector<int> cand;
        for(int i = 0; i < G; i++)
        {
            double e = err[i];
            bool left = (i == 0) || (gf[i] - gf[i - 1] > 1.5 * step) ||
                        (e > 0 ? e >= err[i - 1] : e <= err[i - 1]);
            bool right = (i == G - 1) || (gf[i + 1] - gf[i] > 1.5 * step) ||
                         (e > 0 ? e > err[i + 1] : e < err[i + 1]);
            if(left && right)
                cand.push_back(i);
        }
        // alternation: of neighbours with the same sign keep the larger one
        std::vector<int> alt;
        for(int idx : cand)
        {
            if(!alt.empty() && ((err[idx] > 0) == (err[alt.back()] > 0)))
            {
                if(std::fabs(err[idx]) > std::fabs(err[alt.back()]))
                    alt.back() = idx;
            }
            else
                alt.push_back(idx);
        }
        if((int)alt.size() < R)
            break;              // lost the alternation (numerical trouble)
        while((int)alt.size() > R)
        {
            if(((int)alt.size() - R) & 1)
            {
                // drop the smaller of the two ends
                if(std::fabs(err[alt.front()]) < std::fabs(err[alt.back()]))
                    alt.erase(alt.begin());
                else
                    alt.pop_back();
            }
            else
            {
                // drop the adjacent pair with the smallest error (keeps the alternation)
                int best = 0; double bv = 1e300;
                for(int k = 0; k + 1 < (int)alt.size(); k++)
                {
                    double v = std::max(std::fabs(err[alt[k]]), std::fabs(err[alt[k + 1]]));
                    if(v < bv) { bv = v; best = k; }
                }
                alt.erase(alt.begin() + best, alt.begin() + best + 2);
            }
        }
        double emax = 0.0;
        for(int i : alt) emax = std::max(emax, std::fabs(err[i]));
        bool same = (alt == ext);
        ext = alt;
        if(same || (emax - std::fabs(delta)) <= 1e-7 * std::fabs(delta))
        {
            converged = true;
            break;
        }
    }
    if(!converged)
        return false;
    // the final A(x) through the converged extremals
    for(int k = 0; k < R; k++) xk[k] = gx[ext[k]];
    {
        for(int k = 0; k < R; k++)
        {
            double l = 0.0, s = 1.0;
            for(int j = 0; j < R; j++)
            {
                if(j == k) continue;
                double d = 2.0 * (xk[k] - xk[j]);
                if(d < 0) { s = -s; d = -d; }
                l += std::log(d > 1e-300 ? d : 1e-300);
            }
            lw[k] = -l; sg[k] = s;
        }
        double lmax = *std::max_element(lw.begin(), lw.end()), num = 0.0, den = 0.0;
        for(int k = 0; k < R; k++)
        {
            double g = sg[k] * std::exp(lw[k] - lmax);
            num += g * gd[ext[k]];
            den += g * ((k & 1) ? -1.0 : 1.0) / gw[ext[k]];
        }
        delta = num / den;
        for(int k = 0; k < R; k++)
            ck[k] = gd[ext[k]] - ((k & 1) ? -1.0 : 1.0) * delta / gw[ext[k]];
        for(int k = 0; k < R - 1; k++)
        {
            double l = 0.0, s = 1.0;
            for(int j = 0; j < R - 1; j++)
            {
                if(j == k) continue;
                double d = 2.0 * (xk[k] - xk[j]);
                if(d < 0) { s = -s; d = -d; }
                l += std::log(d > 1e-300 ? d : 1e-300);
            }
            lw[k] = -l; sg[k] = s;
        }
        lmax = -1e300;
        for(int k = 0; k < R - 1; k++) lmax = std::max(lmax, lw[k]);
        for(int k = 0; k < R - 1; k++) bw[k] = sg[k] * std::exp(lw[k] - lmax);
    }
    auto evalA = [&](double f) {
        double x = std::cos(2.0 * kPi * f), n = 0.0, d = 0.0;
        for(int k = 0; k < R - 1; k++)
        {
            double t = x - xk[k];
            if(std::fabs(t) < 1e-14) return ck[k];
            t = bw[k] / t;
            n += t * ck[k];
            d += t;
        }
        return n / d;
    };
    // impulse response from A at f = k / N
    std::vector<double> A(M + 1);
    for(int k = 0; k <= M; k++)
        A[k] = evalA((double)k / (double)N);
    h.assign(N, 0.0);
    for(int n = 0; n <= M; n++)
    {
        double s = A[0];
        for(int k = 1; k <= M; k++)
            s += 2.0 * A[k] * std::cos(2.0 * kPi * (double)k * (double)(n - M) / (double)N);
        h[n] = h[N - 1 - n] = s / (double)N;
    }
    dev = std::fabs(delta);
    return true;
}


// ============================================================================================
// QUISK filters
// ============================================================================================

// HB45: half band, rate 96, pass 16, centre 24, stop 32, 45 taps (QUISK filter.c);
// coefficients of the odd taps 1, 3, .. 21 (and mirrored), the centre tap is 0.5
static const double kHB45Odd[11] = {
    0.000018566625444266, -0.000118469698701817, 0.000457318798253456,
    -0.001347840471412094, 0.003321838571445455, -0.007198422696929033, 0.014211106939802483,
    -0.026424776824073383, 0.048414810444971007, -0.096214669073304823, 0.314881034738348550 };

static void makeHB45(double *h)
{
    for(int i = 0; i < 45; i++)
        h[i] = 0.0;
    for(int k = 0; k < 11; k++)
    {
        h[2 * k + 1] = kHB45Odd[k];
        h[43 - 2 * k] = kHB45Odd[k];
    }
    h[22] = 0.5;
}

// delays, samples at 48 kHz, of the decimators to each ring and of the interpolators back
static const int kDecDelay48[4]    = { 0, 22, 22 + 97, 22 + 44 + 194 };
static const int kInterpDelay48[4] = { 0, 22, 49 + 22, 98 + 44 + 22 };
static const double kRates[4] = { 48000.0, 24000.0, 12000.0, 6000.0 };

// usable band of each ring (Hz): the highest audio frequency (the interpolators back to 48 kHz
// are flat to it) and the highest stop band edge of the band-pass filter (no aliases there)
static const double kAudioMax[4] = { 24000.0, 8800.0, 4000.0, 2000.0 };
static const double kStopMax[4]  = { 24000.0, 8800.0, 5800.0, 2900.0 };

// the filter spec of QUISK: 0.2 dB ripple (+-0.1 dB), 100 dB stop band, shape factor 1.2
static const double kRippleDev = 0.011579;          // 10^(0.1/20) - 1
static const double kStopDev = 1e-5;                // -100 dB
static const int kMaxTaps = 1001;

static double transitionHz(double bw, double rate)
{
    // shape 1.2: each skirt is 0.1 x the width; at least 30 Hz (QUISK's 200 Hz CW filter: 30 Hz)
    // and rate / 200 (the length stays below about 800 taps)
    return std::max(0.1 * bw, std::max(30.0, rate / 200.0));
}

// ============================================================================================
// small blocks
// ============================================================================================

void QRxChain::CDecim2::init(const double *h, int n)
{
    L = n;
    idx.clear();
    val.clear();
    for(int k = 0; k < n; k++)
    {
        if(h[k] != 0.0)
        {
            idx.push_back(L - 1 - k);
            val.push_back(h[k]);
        }
    }
    hist.assign(2 * L, cpx(0, 0));
    pos = 0;
    odd = false;
}

void QRxChain::CDecim2::reset()
{
    std::fill(hist.begin(), hist.end(), cpx(0, 0));
    pos = 0;
    odd = false;
}

bool QRxChain::CDecim2::push(const cpx &x, cpx &y)
{
    hist[pos] = x;
    hist[pos + L] = x;
    if(++pos >= L)
        pos = 0;
    odd = !odd;
    if(odd)
        return false;
    const cpx *p = &hist[pos];          // oldest first
    double re = 0.0, im = 0.0;
    const int n = (int)idx.size();
    for(int k = 0; k < n; k++)
    {
        re += val[k] * p[idx[k]].real();
        im += val[k] * p[idx[k]].imag();
    }
    y = cpx(re, im);
    return true;
}

void QRxChain::DInterp2::init(const double *h, int n)
{
    L = (n + 1) / 2;
    p0.assign(L, 0.0);
    p1.assign(L, 0.0);
    // y[2m + q] = 2 sum_j h[2j + q] x[m - j]; history p[i] = x[m - (L - 1 - i)]
    for(int i = 0; i < L; i++)
    {
        int j = L - 1 - i;
        if(2 * j < n)     p0[i] = 2.0 * h[2 * j];
        if(2 * j + 1 < n) p1[i] = 2.0 * h[2 * j + 1];
    }
    hist.assign(2 * L, 0.0);
    pos = 0;
}

void QRxChain::DInterp2::reset()
{
    std::fill(hist.begin(), hist.end(), 0.0);
    pos = 0;
}

void QRxChain::DInterp2::push(double x, double &y0, double &y1)
{
    hist[pos] = x;
    hist[pos + L] = x;
    if(++pos >= L)
        pos = 0;
    const double *p = &hist[pos];
    double a = 0.0, b = 0.0;
    for(int i = 0; i < L; i++)
    {
        a += p0[i] * p[i];
        b += p1[i] * p[i];
    }
    y0 = a;
    y1 = b;
}

// ============================================================================================
// QRxChain
// ============================================================================================

QRxChain::QRxChain()
    : oscPhase(0.0), pathA(0), pathB(0), fadePos(0), fadeLen(960), pending(0),
      reqNew(false), quit(false), lastDelay48(0.0), lastRateIdx(-1),
      sDemod(DemodSSB), sLow(100.0), sHigh(2800.0), sAgcMode(AgcMed), sTopDb(85.0),
      sFixedDb(20.0), sLookMs(15.0), sVol(1.0), sPan(0.5), sOsc(0.0),
      agcSize(0), agcRead(0), agcStart(0), agcClipping(false), agcMax(1e-9), agcGain(1.0),
      agcDelta(0.0), agcTarget(1.0), agcLookUsed(-1.0), agcTr(1e-5), agcRelease(1.0),
      mtSum(0.0), mtCnt(0), mtIn(0), mtPeakI(0.0f), mtPeakQ(0.0f), sigAvg(-200.0),
      mSig(-200.0f), mSigAvg(-200.0f), mAdcI(-200.0f), mAdcQ(-200.0f), mDelayMs(0.0),
      mAgcGainDb(0.0), mTaps(0), mRate(0), eqSoftSerial(0), agcInSum(0.0), agcInCnt(0), nfIdx(0), nfCount(0),
      sBin(false), sSqlOn(false), sSqlDb(-160.0), sqlGain(1.0), sqlTarget(1.0),
      wd(0), wdId(0), sNb(false), sNb2(false), postQuit(false), postObj(0), postReady(false),
      pinW(0), poutW(0), cfgSerial(0), reqSerial(0), doneSerial(0), doneAny(false), doneDelay(0),
      appliedSerial(0), postG(0.0), postLat(2 * POST_B), postSettle(0), mPostMs(0.0), mPostUnder(0)
{
    static std::atomic<int> instances(0);
    wdId = instances.fetch_add(1) % 4;      // WDSP has 4 EXT blankers of each kind (ids 0..3)
    cfg.anf = false; cfg.anfTaps = 64; cfg.anfDelay = 16; cfg.anfMu = 1e-4; cfg.anfGamma = 0.1;
    cfg.nr = false; cfg.nrType = NrNnr; cfg.nrp = NrParams();
    nrSoftSerial.store(0);
    dfnr = 0;
    cfg.eq = false; cfg.eqPre = cfg.eqLow = cfg.eqMid = cfg.eqHigh = 0;
    for(int k = 0; k < 4; k++)
        ring[k].init(4096);
    double hb[45];
    makeHB45(hb);
    decA.init(hb, 45);
    decB.init(kFilt48dec24Coefs, 98);
    decC.init(hb, 45);
    decD.init(kFilt48dec24Coefs, 98);
    for(int k = 0; k < RETIRE_SLOTS; k++)
        retired[k].store(0);
    req.demod = DemodSSB;
    req.low = 100.0;
    req.high = 2800.0;
    req.bin = false;
    req.serial = 0;
    agcBuf.reserve(48 * 50 + 1);        // the longest look-ahead: no allocation in the audio thread
    agcBufQ.reserve(48 * 50 + 1);
    agcInit(48 * 15);
    designer = std::thread(&QRxChain::designerLoop, this);
}

QRxChain::~QRxChain()
{
    {
        std::lock_guard<std::mutex> lk(reqMutex);
        quit = true;
    }
    reqCv.notify_all();
    if(designer.joinable())
        designer.join();
    {
        std::lock_guard<std::mutex> lk(postMx);
        postQuit = true;
    }
    postCv.notify_all();
    if(postThread.joinable())
        postThread.join();
    if(wd)
    {
        wd->destroy_anbEXT(wdId);
        wd->destroy_nobEXT(wdId);
    }
    delete pending.exchange(0);
    cleanRetired();
    delete pathA;
    delete pathB;
}

// ---- settings ------------------------------------------------------------------------------

void QRxChain::setDemod(int demod)
{
    if(demod != DemodAM && demod != DemodFM && demod != DemodSAM)
        demod = DemodSSB;
    std::lock_guard<std::mutex> lk(reqMutex);
    sDemod.store(demod);
    req.demod = demod;
    req.serial++;
    reqNew = true;
    reqCv.notify_all();
}

void QRxChain::setFilter(double lowHz, double highHz)
{
    if(lowHz > highHz)
        std::swap(lowHz, highHz);
    if(highHz - lowHz < 10.0)
    {
        double c = 0.5 * (lowHz + highHz);
        lowHz = c - 5.0;
        highHz = c + 5.0;
    }
    std::lock_guard<std::mutex> lk(reqMutex);
    sLow.store(lowHz);
    sHigh.store(highHz);
    req.low = lowHz;
    req.high = highHz;
    req.serial++;
    reqNew = true;
    reqCv.notify_all();
}

void QRxChain::setAgcMode(int mode)        { sAgcMode.store(mode < 0 || mode > 4 ? AgcMed : mode); }
void QRxChain::setAgcTopDb(double db)      { sTopDb.store(db); }
void QRxChain::setFixedGainDb(double db)   { sFixedDb.store(db); }
void QRxChain::setAgcLookAheadMs(double ms) { sLookMs.store(std::min(50.0, std::max(2.0, ms))); }
void QRxChain::setOutputGain(double g)     { sVol.store(g); }
void QRxChain::setPan(double pos)          { sPan.store(std::min(1.0, std::max(0.0, pos))); }
void QRxChain::setOsc(double hz)           { sOsc.store(hz); }

void QRxChain::setBinaural(bool on)
{
    std::lock_guard<std::mutex> lk(reqMutex);
    if(sBin.load() == on)
        return;
    sBin.store(on);
    req.bin = on;                   // a new path with the second (Q) channel
    req.serial++;
    reqNew = true;
    reqCv.notify_all();
}

void QRxChain::setSquelch(bool on, double thresholdDb)
{
    sSqlDb.store(thresholdDb);
    sSqlOn.store(on);
}

// ---- WDSP ------------------------------------------------------------------------------------

void QRxChain::setWdsp(const QRxWdsp *api)
{
    if(wd || !api)
        return;
    wd = api;
    // the blankers of Thetis: tau, hang, advance 0.1 ms, back tau 50 ms; one sample per call
    wd->create_anbEXT(wdId, 1, 1, 48000.0, 0.0001, 0.0001, 0.0001, 0.05, 4.95);
    wd->create_nobEXT(wdId, 1, 0, 1, 48000.0, 0.0001, 0.0001, 0.0001, 0.05, 4.95);
    pin.assign(POST_RING, 0.0);
    pout.assign(POST_RING, 0.0);
    postThread = std::thread(&QRxChain::postLoop, this);
}

void QRxChain::setNb(bool on, double threshold)
{
    if(wd)
        wd->SetEXTANBThreshold(wdId, threshold);
    sNb.store(on && wd);
}

void QRxChain::setNb2(bool on, double threshold)
{
    if(wd)
        wd->SetEXTNOBThreshold(wdId, threshold);
    sNb2.store(on && wd);
}

void QRxChain::setAnf(bool on, int taps, int delay, double twoMu, double gamma)
{
    std::lock_guard<std::mutex> lk(cfgMx);
    cfg.anf = on;
    cfg.anfTaps = taps;
    cfg.anfDelay = delay;
    cfg.anfMu = twoMu;
    cfg.anfGamma = gamma;
    cfgSerial.fetch_add(1);
}

void QRxChain::setNr(bool on, int type, const NrParams &p)
{
    std::lock_guard<std::mutex> lk(cfgMx);
    if(cfg.nr == on && cfg.nrType == type)
    {
        if(cfg.nrp == p)
            return;
        // the same method on / off, other settings: in place (a slider of the NR settings moves).
        // The NNR model changes the delay: that one with the cross-fade.
        const bool full = on && type == NrNnr && cfg.nrp.nnrModel != p.nnrModel;
        cfg.nrp = p;
        if(full)
            cfgSerial.fetch_add(1);
        else
            nrSoftSerial.fetch_add(1);
        return;
    }
    cfg.nr = on;
    cfg.nrType = type;
    cfg.nrp = p;
    cfgSerial.fetch_add(1);
}

// post thread: the NR of the configuration into WDSP (NNR, EMNR) and DFNNR
void QRxChain::applyNr(const PostCfg &c)
{
    const NrParams &p = c.nrp;
    const bool nnr = c.nr && c.nrType == NrNnr;
    const bool emnr = c.nr && c.nrType == NrEmnr;
    const bool df = c.nr && c.nrType == NrDfnr;
    wd->audioSetEMNR(postObj, emnr, p.nr2Gain, p.nr2Npe, p.nr2Ae ? 1 : 0);
    if(wd->audioSetEMNRPost2)
        wd->audioSetEMNRPost2(postObj, emnr && p.nr2Fill, p.nr2FillFactor, p.nr2FillLevel,
                              p.nr2FillTaperHz, p.nr2FillDecayS);
    if(wd->audioSetEMNRMask)
        wd->audioSetEMNRMask(postObj, p.nr2Threshold, p.nr2Reduction, p.nr2Naturalness,
                             p.nr2SmoothTauS());
    if(wd->audioSetNNRTuning)
        wd->audioSetNNRTuning(postObj, p.nnrAlpha, p.nnrKnee, p.nnrTau, p.nnrMaxGain,
                              p.nnrAttackMs, p.nnrReleaseMs);
    wd->audioSetNNR(postObj, nnr, p.nnrModel, p.nnrFloorDb());
    if(df && !dfnr)
    {
        // the first time: deepfilter.dll and the model (df_create reads the model: a moment)
        const char *model = 0;
        const DfnrFilter::Api *api = DfnrFilter::api(&model);
        if(api)
        {
            dfnr = new DfnrFilter(api, model);
            if(!dfnr->isValid())
            {
                delete dfnr;
                dfnr = 0;
            }
        }
    }
    if(dfnr)
        dfnr->setParams(p.dfnrAttenDb, p.dfnrBeta);
}

void QRxChain::setEq(bool on, int preamp, int low, int mid, int high)
{
    std::lock_guard<std::mutex> lk(cfgMx);
    if(cfg.eq && on)
    {
        // only the gains (a slider is moved): the new EQ is put in at once (as WDSP / Thetis do),
        // without the fade to the direct audio and back - that, many times a second while the
        // slider moves, sounded like a jumping EQ
        if(cfg.eqPre == preamp && cfg.eqLow == low && cfg.eqMid == mid && cfg.eqHigh == high)
            return;
        cfg.eqPre = preamp;
        cfg.eqLow = low;
        cfg.eqMid = mid;
        cfg.eqHigh = high;
        eqSoftSerial.fetch_add(1);
        return;
    }
    cfg.eq = on;
    cfg.eqPre = preamp;
    cfg.eqLow = low;
    cfg.eqMid = mid;
    cfg.eqHigh = high;
    cfgSerial.fetch_add(1);
}

// Post-processing thread: makes the WDSP audio object, then processes the audio that the audio
// thread writes into pin, in blocks of POST_B, into pout; applies a new configuration when the
// audio thread asks for it (at a moment when the processed audio is not heard)
void QRxChain::postLoop()
{
    static std::mutex fftwMx;           // the FFTW planner is not thread-safe
    {
        std::lock_guard<std::mutex> lk(fftwMx);
        if(wd->wisdomFile[0])
            wd->wisdomLoad(wd->wisdomFile);
        void *o = wd->audioCreate(POST_B, 48000);
        if(wd->wisdomFile[0])
            wd->wisdomSave(wd->wisdomFile);
        postObj = o;
    }
    postReady.store(true);
    std::vector<double> buf(2 * POST_B);
    uint64_t rd = 0;
    bool first = true;
    unsigned eqSoftDone = eqSoftSerial.load();
    unsigned nrSoftDone = nrSoftSerial.load();
    bool dfRun = false;                 // DFNNR runs (after the WDSP modules)
    for(;;)
    {
        {
            std::unique_lock<std::mutex> lk(postMx);
            postCv.wait_for(lk, std::chrono::milliseconds(5));
            if(postQuit)
                break;
        }
        // a new configuration
        unsigned want = reqSerial.load();
        if(want != doneSerial.load())
        {
            PostCfg c;
            {
                std::lock_guard<std::mutex> lk(cfgMx);
                c = cfg;
            }
            wd->audioSetEQ(postObj, c.eq, c.eqPre, c.eqLow, c.eqMid, c.eqHigh);
            wd->audioSetANF(postObj, c.anf, c.anfTaps, c.anfDelay, c.anfMu, c.anfGamma);
            applyNr(c);
            dfRun = c.nr && c.nrType == NrDfnr && dfnr;
            if(dfRun)
                dfnr->reset();
            doneDelay.store(wd->audioDelay(postObj) + (dfRun ? dfnr->delaySamples() : 0));
            doneAny.store(c.any());
            doneSerial.store(want);
            eqSoftDone = eqSoftSerial.load();
            nrSoftDone = nrSoftSerial.load();
        }
        // new NR settings, the same method: in place (between two blocks)
        if(nrSoftSerial.load() != nrSoftDone)
        {
            nrSoftDone = nrSoftSerial.load();
            PostCfg c;
            {
                std::lock_guard<std::mutex> lk(cfgMx);
                c = cfg;
            }
            applyNr(c);
        }
        // new EQ gains, the EQ on: in place (between two blocks)
        if(eqSoftSerial.load() != eqSoftDone)
        {
            eqSoftDone = eqSoftSerial.load();
            PostCfg c;
            {
                std::lock_guard<std::mutex> lk(cfgMx);
                c = cfg;
            }
            wd->audioSetEQ(postObj, c.eq, c.eqPre, c.eqLow, c.eqMid, c.eqHigh);
        }
        uint64_t w = pinW.load(std::memory_order_acquire);
        if(first || w - rd > POST_RING / 2)
        {
            rd = (w / POST_B) * POST_B;         // start (or after a stall): from the newest block
            poutW.store(rd, std::memory_order_release);
            first = false;
        }
        while(w - rd >= (uint64_t)POST_B)
        {
            for(int i = 0; i < POST_B; i++)
            {
                buf[2 * i] = pin[(rd + i) & (POST_RING - 1)];
                buf[2 * i + 1] = 0.0;
            }
            HEAP_CHECK("QRx post before WDSP", 100);
            wd->audioProcess(postObj, &buf[0]);
            if(dfRun)
                dfnr->process(&buf[0], POST_B, 2);
            HEAP_CHECK("QRx post after WDSP", 100);
            for(int i = 0; i < POST_B; i++)
                pout[(rd + i) & (POST_RING - 1)] = buf[2 * i];
            rd += POST_B;
            poutW.store(rd, std::memory_order_release);
        }
    }
    void *o = postObj;
    postObj = 0;
    postReady.store(false);
    delete dfnr;
    dfnr = 0;
    if(o)
    {
        std::lock_guard<std::mutex> lk(fftwMx);
        wd->audioDestroy(o);
    }
}

// Audio thread, one sample of the demodulated audio (48 kHz, before the AGC): into the post
// thread, and the output: direct when nothing is on (untouched), else the processed audio,
// cross-faded (20 ms) on every change. A change is applied while only the direct audio is heard.
double QRxChain::postSample(double v)
{
    if(!postReady.load(std::memory_order_relaxed))
        return v;
    const uint64_t w = pinW.load(std::memory_order_relaxed);
    pin[w & (POST_RING - 1)] = v;
    pinW.store(w + 1, std::memory_order_release);
    if((w & (POST_B - 1)) == POST_B - 1)
        postCv.notify_one();

    const unsigned want = cfgSerial.load(std::memory_order_relaxed);
    double target;
    if(want != appliedSerial)
    {
        target = 0.0;                           // fade out first
        if(postG <= 0.0)
        {
            if(reqSerial.load() != want)
                reqSerial.store(want);
            else if(doneSerial.load() == want)
            {
                appliedSerial = want;
                // ring latency: blocks + room for the bursts of the neural NR
                const int d = doneDelay.load();
                postLat = (d > 0) ? 1280 : 2 * POST_B;
                postSettle = w + postLat + d + POST_B;
                mPostMs.store(doneAny.load() ? (postLat + d) / 48.0 : 0.0);
            }
        }
    }
    else
        target = (doneAny.load(std::memory_order_relaxed) && !sBin.load(std::memory_order_relaxed) &&
                  w >= postSettle) ? 1.0 : 0.0;
    // the processed audio of this sample time (postLat samples old)
    double p = 0.0;
    if(postG > 0.0 || target > 0.0)
    {
        const uint64_t j = w - (uint64_t)postLat;
        if(w >= (uint64_t)postLat && j < poutW.load(std::memory_order_acquire))
            p = pout[j & (POST_RING - 1)];
        else
        {
            mPostUnder.fetch_add(1, std::memory_order_relaxed);
            target = 0.0;                       // late: back to the direct audio
        }
    }
    const double step = 1.0 / 960.0;
    if(postG < target)
        postG = std::min(target, postG + step);
    else if(postG > target)
        postG = std::max(target, postG - step);
    if(postG <= 0.0)
        return v;
    double g = 0.5 - 0.5 * std::cos(kPi * postG);
    return (1.0 - g) * v + g * p;
}

// ---- designer thread -----------------------------------------------------------------------

void QRxChain::cleanRetired()
{
    for(int k = 0; k < RETIRE_SLOTS; k++)
        delete retired[k].exchange(0);
}

void QRxChain::designerLoop()
{
    for(;;)
    {
        Request r;
        {
            std::unique_lock<std::mutex> lk(reqMutex);
            reqCv.wait_for(lk, std::chrono::milliseconds(200), [this] { return reqNew || quit; });
            if(quit)
                return;
            if(!reqNew)
            {
                lk.unlock();
                HEAP_CHECK("QRx designer idle", 0);
                cleanRetired();
                continue;
            }
            r = req;
            reqNew = false;
        }
        HEAP_CHECK("QRx designer before cleanRetired", 0);
        cleanRetired();
        HEAP_CHECK("QRx designer after cleanRetired", 0);
        auto now = std::chrono::steady_clock::now();
        bool dragging = lastDelay48 > 0.0 && (now - lastReqTime) < std::chrono::milliseconds(1000);
        lastReqTime = now;
        // while dragging: stay at the rate of the playing filter when the new one fits there
        Path *p = buildPath(r, dragging ? lastRateIdx : -1);
        HEAP_CHECK("QRx designer built", 0);
        lastRateIdx = p->rateIdx;
        // the same delay as the filter playing now (padding by a read offset), when that costs
        // little: then the cross-fade mixes two signals in phase - no comb filter, no dip.
        // A longer filter sets the delay; while the width is dragged (requests less than 1 s
        // apart) with 20 % reserve so the next steps do not change it again.
        {
            double nat = p->delay48;
            double target = nat;
            if(lastDelay48 >= nat && lastDelay48 <= nat * 1.33 + 48.0)
                target = lastDelay48;
            else if(dragging && lastDelay48 < nat)
                target = nat + 0.20 * 0.5 * (double)(p->N - 1) * p->D;
            int lag = (int)((target - nat) / (double)p->D + 0.5);
            lag = std::max(0, std::min(lag, ring[0].size - p->N - 600));
            p->lag = lag;
            p->delay48 = nat + (double)lag * p->D;
#ifdef QRX_DEBUG
            fprintf(stderr, "design %.0f..%.0f rate %.0f N %d nat %.1f last %.1f drag %d -> lag %d delay %.1f\n",
                    r.low, r.high, p->rate, p->N, nat, lastDelay48, (int)dragging, lag, p->delay48);
#endif
            lastDelay48 = p->delay48;
        }
        {
            std::lock_guard<std::mutex> lk(reqMutex);
            if(reqNew || quit)
            {
                delete p;               // a newer request came: design that one
                continue;
            }
        }
        delete pending.exchange(p);     // not taken yet: replaced by the newer one
    }
}

// equiripple low-pass prototype: pass band edge bw/2, stop band edge bw/2 + transition
bool QRxChain::designPrototype(double rate, double bw, std::vector<double> &h)
{
    long long key = (long long)rate * 100000000LL + (long long)std::llround(bw * 10.0);
    std::map<long long, std::vector<double> >::iterator it = protoCache.find(key);
    if(it != protoCache.end())
    {
        h = it->second;
        return true;
    }
    const double trans = transitionHz(bw, rate);
    double fp = 0.5 * bw / rate;
    double fs = (0.5 * bw + trans) / rate;
    if(fs > 0.49)
    {
        fs = 0.49;
        if(fp > fs - 0.005)
            fp = fs - 0.005;
    }
    const double A = -20.0 * std::log10(std::sqrt(kRippleDev * kStopDev));
    const double W = kRippleDev / kStopDev;
    int N = (int)std::ceil((A - 13.0) / (14.6 * (fs - fp))) + 1;
    if(N > kMaxTaps)
    {
        // too long: a softer skirt instead
        N = kMaxTaps;
        fs = fp + (A - 13.0) / (14.6 * (double)(kMaxTaps - 1));
        if(fs > 0.49)
            fs = 0.49;
    }
    if(N < 11)
        N = 11;
    N |= 1;
    bool ok = false;
    for(int t = 0; t < 6 && N <= kMaxTaps; t++)
    {
        double dev = 0.0;
        if(remezLowpass(N, fp, fs, W, h, dev) && dev <= kRippleDev * 1.03)
        {
            ok = true;
            break;
        }
        N += 2 * std::max(1, N / 60);   // the estimate is short for very narrow pass bands
    }
    if(!ok)
    {
        // fall-back: Kaiser window, 100 dB
        const double beta = 10.06;
        int n = (int)std::ceil((100.0 - 7.95) / (14.36 * (fs - fp))) + 1;
        n = std::min(n, kMaxTaps) | 1;
        const int M = (n - 1) / 2;
        const double fc = 0.5 * (fp + fs);
        h.assign(n, 0.0);
        auto bessel0 = [](double x) {
            double s = 1.0, t = 1.0;
            for(int k = 1; k < 60; k++) { t *= (x / (2.0 * k)) * (x / (2.0 * k)); s += t; if(t < 1e-17 * s) break; }
            return s;
        };
        double i0b = bessel0(beta), sum = 0.0;
        for(int k = 0; k < n; k++)
        {
            int m = k - M;
            double r = (double)m / (double)M;
            double w = bessel0(beta * std::sqrt(std::max(0.0, 1.0 - r * r))) / i0b;
            double s = (m == 0) ? 2.0 * fc : std::sin(2.0 * kPi * fc * m) / (kPi * m);
            h[k] = s * w;
            sum += h[k];
        }
        for(int k = 0; k < n; k++)
            h[k] /= sum;
    }
    protoCache[key] = h;
    protoOrder.push_back(key);
    if(protoOrder.size() > 32)
    {
        protoCache.erase(protoOrder.front());
        protoOrder.erase(protoOrder.begin());
    }
    return true;
}

QRxChain::Path *QRxChain::buildPath(const Request &r, int preferRate)
{
    Path *p = new Path;
    p->demod = r.demod;
    p->low = r.low;
    p->high = r.high;
    const double bw = r.high - r.low;
    const double audioMax = std::max(std::fabs(r.low), std::fabs(r.high));
    int ri = 0;
    if(r.demod != DemodFM)
    {
        for(int k = 3; k >= 1; k--)
        {
            const double R = kRates[k];
            if(audioMax <= kAudioMax[k] && audioMax + transitionHz(bw, R) <= kStopMax[k])
            {
                ri = k;
                break;
            }
        }
    }
    if(preferRate >= 0 && preferRate < ri)
        ri = preferRate;                    // a higher rate: fits as well
    p->rateIdx = ri;
    p->rate = kRates[ri];
    p->D = (int)(48000.0 / p->rate + 0.5);

    std::vector<double> proto;
    designPrototype(p->rate, bw, proto);
    p->N = (int)proto.size();
    const int M = (p->N - 1) / 2;
    const double f0 = 0.5 * (r.low + r.high);
    p->taps.resize(p->N);
    for(int k = 0; k < p->N; k++)
    {
        double ph = 2.0 * kPi * f0 * (double)(k - M) / p->rate;
        cpx c = proto[k] * cpx(std::cos(ph), std::sin(ph));
        p->taps[p->N - 1 - k] = c;          // reversed: oldest sample first
    }
    p->next = 0;
    p->lag = 0;
    p->fmPrev = cpx(0, 0);
    p->amDc = 0.0;
    p->amAlpha = 1.0 - 2.0 * kPi * 38.2 / p->rate;      // QUISK: 0.99 at 24 kHz
    // SAM: WDSP amd.c (RXA defaults): lock -2000 .. 2000 Hz, zeta 1, omegaN 250, tauR 20 ms,
    // tauI 1.4 s
    {
        const double zeta = 1.0, omegaN = 250.0, fs = p->rate;
        p->samOmin = 2.0 * kPi * -2000.0 / fs;
        p->samOmax = 2.0 * kPi * 2000.0 / fs;
        p->samG1 = 1.0 - std::exp(-2.0 * omegaN * zeta / fs);
        p->samG2 = -p->samG1 + 2.0 * (1.0 - std::exp(-omegaN * zeta / fs) *
                   std::cos(omegaN / fs * std::sqrt(1.0 - zeta * zeta)));
        p->samPhs = p->samOmega = p->samFil = 0.0;
        p->samDc = p->samDcIns = 0.0;
        p->samMtauR = std::exp(-1.0 / (fs * 0.02));
        p->samMtauI = std::exp(-1.0 / (fs * 1.4));
    }
    p->bin = r.bin && (r.demod == DemodSSB);
    // FM: de-emphasis (QUISK: first order, 300 Hz), audio 300 .. 3000 Hz
    {
        double www = std::tan(kPi * 300.0 / 48000.0);
        double nnn = 1.0 / (1.0 + www);
        p->deA0 = www * nnn;
        p->deA1 = p->deA0;
        p->deB1 = nnn * (www - 1.0);
        p->deX1 = p->deY1 = 0.0;
        auto lp = [](Biquad &b, double fc, double Q) {
            double w0 = 2.0 * kPi * fc / 48000.0, c = std::cos(w0), al = std::sin(w0) / (2.0 * Q), a0 = 1.0 + al;
            b.set((1.0 - c) / 2.0 / a0, (1.0 - c) / a0, (1.0 - c) / 2.0 / a0, -2.0 * c / a0, (1.0 - al) / a0);
        };
        auto hp = [](Biquad &b, double fc, double Q) {
            double w0 = 2.0 * kPi * fc / 48000.0, c = std::cos(w0), al = std::sin(w0) / (2.0 * Q), a0 = 1.0 + al;
            b.set((1.0 + c) / 2.0 / a0, -(1.0 + c) / a0, (1.0 + c) / 2.0 / a0, -2.0 * c / a0, (1.0 - al) / a0);
        };
        lp(p->fmLp1, 3000.0, 0.54119610);
        lp(p->fmLp2, 3000.0, 1.30656296);
        hp(p->fmHp1, 300.0, 0.54119610);
        hp(p->fmHp2, 300.0, 1.30656296);
    }
    // interpolation back to 48 kHz
    double hb[45];
    makeHB45(hb);
    DInterp2 st;
    if(ri >= 2)
    {
        st.init(kAudio24p4Coefs, 50);
        p->interp.push_back(st);
    }
    if(ri == 3)
    {
        st.init(hb, 45);
        p->interp.push_back(st);
    }
    if(ri >= 1)
    {
        st.init(hb, 45);
        p->interp.push_back(st);
    }
    p->interpQ = p->interp;                 // the same chain for the Q channel (binaural)
    p->fr = p->fw = p->fl = 0;
    p->delay48 = kDecDelay48[ri] + kInterpDelay48[ri] + 0.5 * (double)(p->N - 1) * p->D + p->D;
    return p;
}

// ---- audio thread --------------------------------------------------------------------------

void QRxChain::agcInit(int bufSize)
{
    agcBuf.assign(bufSize, 0.0);
    agcBufQ.assign(bufSize, 0.0);
    agcSize = bufSize;
    agcRead = 0;
    agcStart = 0;
    agcClipping = false;
    agcMax = 1e-9;
    agcDelta = 0.0;
}

// QUISK process_agc(): the samples wait agcSize samples in a FIFO. A new sample that would go
// over the maximum output with the present gain starts a linear decrease of the gain that
// reaches the right value just when that sample leaves the FIFO - no overshoot, no clicks.
// Otherwise the gain moves exponentially (release time) to the AGC gain, but not above the
// gain that the largest sample of the FIFO allows.
static const double AGC_MAX_OUT = 0.7;  // QUISK's maximum output (AgcState.max_out = 0.7)

double QRxChain::agcMaxOutDb()
{
    return 20.0 * std::log10(AGC_MAX_OUT);
}

double QRxChain::agcInNoiseDb() const
{
    int n = std::min((int)NF_BLOCKS, nfCount.load(std::memory_order_relaxed));
    if(n <= 0)
        return -200.0;
    std::vector<float> v(n);
    for(int i = 0; i < n; i++)
        v[i] = nfRing[i].load(std::memory_order_relaxed);
    std::nth_element(v.begin(), v.begin() + n / 5, v.end());
    return v[n / 5];
}

void QRxChain::agcSample(double &x, double &q, bool cpx)
{
    const double maxOut = AGC_MAX_OUT;
    // output: the sample that waited agcSize samples, at the present gain
    double out = agcBuf[agcRead] * agcGain;
    double outQ = agcBufQ[agcRead] * agcGain;
    double om = cpx ? std::sqrt(out * out + outQ * outQ) : std::fabs(out);
    if(om > 1.0)
    {
        out /= om;
        outQ /= om;
    }
    agcBuf[agcRead] = x;
    agcBufQ[agcRead] = q;
    double bm = cpx ? std::sqrt(x * x + q * q) : std::fabs(x);
    if(!agcClipping)
    {
        if(bm * agcGain > maxOut)
        {
            agcTarget = maxOut / bm;
            agcDelta = (agcGain - agcTarget) / (double)agcSize;
            agcClipping = true;
            agcMax = bm;
            agcGain -= agcDelta;
        }
        else if(agcRead == agcStart)
        {
            double clipGain = maxOut / std::max(agcMax, 1e-12);
            agcTarget = std::min(agcRelease, clipGain);
            agcMax = bm;
            agcGain = agcGain * (1.0 - agcTr) + agcTarget * agcTr;
        }
        else
        {
            if(agcMax < bm)
                agcMax = bm;
            agcGain = agcGain * (1.0 - agcTr) + agcTarget * agcTr;
        }
    }
    else
    {
        if(bm > agcMax)
        {
            agcMax = bm;
            agcTarget = maxOut / bm;
            double d = (agcGain - agcTarget) / (double)agcSize;
            if(d > agcDelta)
                agcDelta = d;
        }
        agcGain -= agcDelta;
        if(agcGain <= agcTarget)
        {
            agcClipping = false;
            agcGain = agcTarget;
            agcMax = bm;
            agcStart = agcRead;
        }
    }
    if(++agcRead >= agcSize)
        agcRead = 0;
    x = out;
    q = outQ;
}

void QRxChain::runPath(Path *p, bool meter)
{
    const CRing &rg = ring[p->rateIdx];
    const int N = p->N;
    const cpx *tp = &p->taps[0];
    double buf[8], bufQ[8], tmp[8];
    while(p->next < rg.count)
    {
        if(p->next < (uint64_t)p->lag)
        {
            p->next++;              // the very start: nothing that old yet
            for(int i = 0; i < p->D; i++)
                p->put(0.0f, 0.0f);
            continue;
        }
        const cpx *x = rg.endAt(p->next - p->lag, N);
        p->next++;
        double re = 0.0, im = 0.0;
        for(int k = 0; k < N; k++)
        {
            const double xr = x[k].real(), xi = x[k].imag(), tr = tp[k].real(), ti = tp[k].imag();
            re += xr * tr - xi * ti;
            im += xr * ti + xi * tr;
        }
        if(meter)
        {
            mtSum += re * re + im * im;
            mtCnt++;
        }
        double a, aq = 0.0;
        switch(p->demod)
        {
        case DemodSAM:
        {
            // synchronous AM, both sidebands (WDSP amd.c, mode 1, sbmode 0, levelfade on)
            const double vc = std::cos(p->samPhs), vs = std::sin(p->samPhs);
            const double ai = re * vc, bi = re * vs, aqq = im * vc, bq = im * vs;
            double c0 = ai + bq, c1 = -bi + aqq;
            // carrier (DC) removal, 20 ms (WDSP removes it with its audio band-pass after amd)
            p->samDc = p->samMtauR * p->samDc + (1.0 - p->samMtauR) * c0;
            a = c0 - p->samDc;
            if(c0 == 0.0 && c1 == 0.0)
                c0 = 1.0;
            const double det = std::atan2(c1, c0);
            const double del = p->samFil;
            p->samOmega += p->samG2 * det;
            if(p->samOmega < p->samOmin) p->samOmega = p->samOmin;
            if(p->samOmega > p->samOmax) p->samOmega = p->samOmax;
            p->samFil = p->samG1 * det + p->samOmega;
            p->samPhs += del;
            while(p->samPhs >= 2.0 * kPi) p->samPhs -= 2.0 * kPi;
            while(p->samPhs < 0.0) p->samPhs += 2.0 * kPi;
            break;
        }
        case DemodAM:
        {
            double env = std::sqrt(re * re + im * im);
            double d = env + p->amAlpha * p->amDc;      // DC removal (R. G. Lyons p. 553)
            a = d - p->amDc;
            p->amDc = d;
            break;
        }
        case DemodFM:
        {
            cpx y(re, im);
            double di = std::arg(y * std::conj(p->fmPrev));
            p->fmPrev = y;
            di *= 48000.0 / (2.0 * kPi * 5000.0);       // 5 kHz deviation = 1.0
            double de = p->deA0 * di + p->deA1 * p->deX1 - p->deB1 * p->deY1;
            p->deX1 = di;
            p->deY1 = de;
            a = p->fmHp2.run(p->fmHp1.run(p->fmLp2.run(p->fmLp1.run(de))));
            break;
        }
        default:
            a = re;
            aq = im;
            break;
        }
        int cnt = 1;
        buf[0] = a;
        for(size_t s = 0; s < p->interp.size(); s++)
        {
            int c2 = 0;
            for(int i = 0; i < cnt; i++)
            {
                p->interp[s].push(buf[i], tmp[c2], tmp[c2 + 1]);
                c2 += 2;
            }
            for(int i = 0; i < c2; i++)
                buf[i] = tmp[i];
            cnt = c2;
        }
        if(p->bin)
        {
            int cq = 1;
            bufQ[0] = aq;
            for(size_t s = 0; s < p->interpQ.size(); s++)
            {
                int c2 = 0;
                for(int i = 0; i < cq; i++)
                {
                    p->interpQ[s].push(bufQ[i], tmp[c2], tmp[c2 + 1]);
                    c2 += 2;
                }
                for(int i = 0; i < c2; i++)
                    bufQ[i] = tmp[i];
                cq = c2;
            }
        }
        for(int i = 0; i < cnt; i++)
            p->put((float)buf[i], p->bin ? (float)bufQ[i] : (float)buf[i]);
    }
}

void QRxChain::process(const float *inI, const float *inQ, float *outL, float *outR, int n)
{
    HEAP_CHECK("QRx audio in", 100);
    for(int off = 0; off < n; off += 256)
    {
        int m = std::min(256, n - off);
        processChunk(inI + off, inQ + off, outL + off, outR + off, m);
    }
    HEAP_CHECK("QRx audio out", 100);
}

void QRxChain::processAudio(const float *in, float *outL, float *outR, int n)
{
    const double vol = sVol.load(std::memory_order_relaxed);
    const double theta = (1.0 - sPan.load(std::memory_order_relaxed)) * kPi / 2.0;
    const double gl = vol * std::cos(theta), gr = vol * std::sin(theta);
    for(int i = 0; i < n; i++)
    {
        const double v = postSample((double)in[i]);     // NR / ANF / EQ: as for the own receiver
        outL[i] = (float)(v * gl);
        outR[i] = (float)(v * gr);
    }
}

void QRxChain::processChunk(const float *inI, const float *inQ, float *outL, float *outR, int n)
{
    // settings
    const int demodNow = sDemod.load(std::memory_order_relaxed);
    const int agcMode = sAgcMode.load(std::memory_order_relaxed);
    double look = sLookMs.load(std::memory_order_relaxed);
    if(look != agcLookUsed)
    {
        agcLookUsed = look;
        agcInit((int)(look * 48.0 + 0.5));
    }
    static const double relTime[5] = { 1.0, 2.0, 1.0, 0.5, 0.2 };   // s: off, long, slow, med, fast
    agcTr = 1.0 - std::exp(-1.0 / 48000.0 / relTime[agcMode]);
    if(demodNow == DemodFM)
        agcRelease = 5.0;                               // FM: no gain control by the slider
    else if(agcMode == AgcOff)
        agcRelease = std::pow(10.0, sFixedDb.load(std::memory_order_relaxed) / 20.0);
    else
        agcRelease = std::pow(10.0, sTopDb.load(std::memory_order_relaxed) / 20.0);
    const double vol = sVol.load(std::memory_order_relaxed);
    const double theta = (1.0 - sPan.load(std::memory_order_relaxed)) * kPi / 2.0;
    const double gl = vol * std::cos(theta), gr = vol * std::sin(theta);
    const double osc = sOsc.load(std::memory_order_relaxed);

    // a new filter: start the cross-fade
    if(!pathB)
    {
        Path *np = pending.exchange(0);
        if(np)
        {
            np->next = ring[np->rateIdx].count;
            for(int i = 0; i < np->D; i++)
                np->put(0.0f, 0.0f);
            if(!pathA)
                pathA = np;
            else
            {
                pathB = np;
                fadePos = 0;
            }
            mTaps.store(np->N);
            mRate.store((int)np->rate);
            mDelayMs.store((np->delay48 + agcSize) / 48.0);
        }
    }

    // decimation into the rings
    const double dph = 2.0 * kPi * osc / 48000.0;
    const bool nb = sNb.load(std::memory_order_relaxed) && wd;
    const bool nb2 = sNb2.load(std::memory_order_relaxed) && wd;
    const bool bin = sBin.load(std::memory_order_relaxed);
    for(int i = 0; i < n; i++)
    {
        cpx x(inI[i], inQ[i]);
        float ai = std::fabs(inI[i]), aq = std::fabs(inQ[i]);
        if(ai > mtPeakI) mtPeakI = ai;
        if(aq > mtPeakQ) mtPeakQ = aq;
        if(nb || nb2)
        {
            // WDSP noise blankers, on the IQ before everything (as in RXA)
            double s2[2] = { x.real(), x.imag() };
            if(nb)
                wd->xanbEXT(wdId, s2, s2);
            if(nb2)
                wd->xnobEXT(wdId, s2, s2);
            x = cpx(s2[0], s2[1]);
        }
        if(osc != 0.0)
        {
            x *= cpx(std::cos(oscPhase), std::sin(oscPhase));
            oscPhase += dph;
            if(oscPhase > kPi) oscPhase -= 2.0 * kPi;
            else if(oscPhase < -kPi) oscPhase += 2.0 * kPi;
        }
        ring[0].push(x);
        cpx y24;
        if(decA.push(x, y24))
        {
            ring[1].push(y24);
            cpx y12, t12;
            if(decB.push(y24, y12))
                ring[2].push(y12);
            if(decC.push(y24, t12))
            {
                cpx y6;
                if(decD.push(t12, y6))
                    ring[3].push(y6);
            }
        }
    }

    // filters, demodulators, interpolators
    if(pathA)
        runPath(pathA, pathB == 0);
    if(pathB)
        runPath(pathB, true);

    // cross-fade, WDSP post-processing, AGC, squelch, volume, pan
    for(int i = 0; i < n; i++)
    {
        float fv = 0.0f, fq = 0.0f;
        if(pathA)
            pathA->get(fv, fq);
        double v = fv, vq = fq;
        if(pathB)
        {
            float bv, bq;
            pathB->get(bv, bq);
            double g = 0.5 - 0.5 * std::cos(kPi * (double)fadePos / (double)fadeLen);
            v = (1.0 - g) * v + g * bv;
            vq = (1.0 - g) * vq + g * bq;
            if(++fadePos >= fadeLen)
            {
                Path *old = pathA;
                pathA = pathB;
                pathB = 0;
                bool done = false;
                for(int k = 0; k < RETIRE_SLOTS && !done; k++)
                {
                    Path *e = 0;
                    done = retired[k].compare_exchange_strong(e, old);
                }
                if(!done)
                    delete old;     // all slots busy (never in practice)
            }
        }
        if(!bin)
        {
            v = postSample(v);
            vq = v;
        }
        else
            postSample(0.5 * (v + vq));     // keeps the post thread fed; the output is not used
        agcInSum += bin ? 0.5 * (v * v + vq * vq) : v * v;    // noise at the AGC input
        agcInCnt++;
        agcSample(v, vq, bin);
        // squelch: 5 ms fades
        if(sqlGain < sqlTarget)
            sqlGain = std::min(sqlTarget, sqlGain + 1.0 / 240.0);
        else if(sqlGain > sqlTarget)
            sqlGain = std::max(sqlTarget, sqlGain - 1.0 / 240.0);
        if(bin)
        {
            // binaural: I to the first channel, Q to the second, no pan (as DttSP)
            outL[i] = (float)(v * vol * sqlGain);
            outR[i] = (float)(vq * vol * sqlGain);
        }
        else
        {
            outL[i] = (float)(v * gl * sqlGain);
            outR[i] = (float)(v * gr * sqlGain);
        }
    }

    // meters, once per METER_BLOCK samples (does not depend on any buffer size)
    mtIn += n;
    const int blk = METER_BLOCK;
    if(mtIn >= blk)
    {
        mtIn -= blk;
        if(mtIn >= blk)
            mtIn = 0;
        float s = -200.0f;
        if(mtCnt > 0)
            s = (float)(10.0 * std::log10(mtSum / (double)mtCnt * (double)blk + 1e-20));
        sigAvg = 0.95 * sigAvg + 0.05 * s;
        // squelch (DttSP: the power of the block after the filter against the threshold)
        sqlTarget = (sSqlOn.load(std::memory_order_relaxed) && s < sSqlDb.load(std::memory_order_relaxed))
                    ? 0.0 : 1.0;
        if(sigAvg < -200.0) sigAvg = -200.0;
        mSig.store(s, std::memory_order_relaxed);
        mSigAvg.store((float)sigAvg, std::memory_order_relaxed);
        mAdcI.store((float)(20.0 * std::log10(mtPeakI + 1e-10)), std::memory_order_relaxed);
        mAdcQ.store((float)(20.0 * std::log10(mtPeakQ + 1e-10)), std::memory_order_relaxed);
        mAgcGainDb.store(20.0 * std::log10(agcGain + 1e-20), std::memory_order_relaxed);
        // noise of the filter output before NR / ANF / EQ, as the SSB audio sees it (the real
        // part: half the complex power) - NR must not count as less noise for Auto RF
        if(mtCnt > 0)
        {
            nfRing[nfIdx].store((float)(10.0 * std::log10(0.5 * mtSum / mtCnt + 1e-30)), std::memory_order_relaxed);
            nfIdx = (nfIdx + 1) % NF_BLOCKS;
            if(nfCount.load(std::memory_order_relaxed) < NF_BLOCKS)
                nfCount.fetch_add(1, std::memory_order_relaxed);
        }
        agcInSum = 0.0;
        agcInCnt = 0;
        mtSum = 0.0;
        mtCnt = 0;
        mtPeakI = mtPeakQ = 0.0f;
    }
}
