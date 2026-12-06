// "DFT" CW decoder: see DftCwDecoder.h
#define _USE_MATH_DEFINES
#include "DftCwDecoder.h"
#include <cmath>
#include <map>
#include <algorithm>
#include <cstdio>

#ifndef DFT_LF
#define DFT_LF 0.6                      // the average: this part of a dot (0.45 .. 1.0 tried: 0.6 best)
#endif

DftCwDecoder::DftCwDecoder(double sampleRate, int dftSize)
    : fs(sampleRate), N(dftSize), step(dftSize / 4), bin(0), startBin(0), capN(0), pitchSet(700.0), afc(true), bufRd(0),
      down(false), samplesInState(0), charDone(true), wordDone(true), floorMag(0.01f),
      dotMs(60.0), smooth(0.15), afcHold(0), peakMag(0.0f), hist(96, 0.0f), histPos(0), histN(0),
      trigDb(13.0), fineHz(700.0), mixPh(0.0), mr(400, 0.0f), mi(400, 0.0f), mPos(0), mLen(0), sr(0.0), si(0.0),
      tickCnt(0), ehist(1500, 0.0f), ePos(0), eN(0), eUpd(0), floorP(0.0f), markP(0.0f), pend(0),
      ticksInState(0)
{
    win.resize(N);
    for(int i = 0; i < N; i++)
        win[i] = (float)(0.5 * (1.0 - std::cos(2.0 * M_PI * i / (N - 1))));
    setPitch(700.0);
}

void DftCwDecoder::setPitch(double hz)
{
    pitchSet = hz;
    bin = (int)std::lround(hz * N / fs);
    if(bin < 2) bin = 2;
    if(bin > N / 2 - 2) bin = N / 2 - 2;
    startBin = bin;
    fineHz = hz;
    capAcc.clear();
    capN = 0;
}

void DftCwDecoder::reset()
{
    buf.clear();
    bufRd = 0;
    down = false;
    samplesInState = 0;
    symbol.clear();
    charDone = wordDone = true;
    floorMag = 0.01f;
    peakMag = 0.0f;
    std::fill(hist.begin(), hist.end(), 0.0f);
    histPos = histN = 0;
    dotMs = 60.0;
    marks.clear();
    std::fill(mr.begin(), mr.end(), 0.0f);
    std::fill(mi.begin(), mi.end(), 0.0f);
    mPos = mLen = 0;
    sr = si = 0.0;
    tickCnt = 0;
    std::fill(ehist.begin(), ehist.end(), 0.0f);
    ePos = eN = eUpd = 0;
    floorP = markP = 0.0f;
    pend = 0;
    ticksInState = 0;
    afcHold = 0;
    setPitch(pitchSet);
}

float DftCwDecoder::binMag(int k) const
{
    double re = 0.0, im = 0.0;
    const double w = 2.0 * M_PI * k / N;
    const float *x = &buf[bufRd];
    for(int n = 0; n < N; n++)
    {
        const double v = x[n] * win[n];
        re += v * std::cos(w * n);
        im -= v * std::sin(w * n);
    }
    return (float)std::sqrt(re * re + im * im);
}

std::string DftCwDecoder::process(const float *x, int n)
{
    std::string out;
    // the keying path: every sample
    // the tone: the one given (AFC off), else the AFC estimate between the bins - a mixer a bin
    // off (15.6 Hz) loses most of a dot in the 0.6 dot average
    const double f = afc ? fineHz : pitchSet;
    const double dph = 2.0 * M_PI * f / fs;
    int L = (int)std::lround(DFT_LF * dotMs * fs / 1000.0);
    L = std::max(24, std::min((int)mr.size(), L));
    if(L != mLen)
    {
        // a new length: the sums again over the last L samples
        mLen = L;
        sr = si = 0.0;
        for(int k = 1; k <= L; k++)
        {
            const int q = (mPos - k + (int)mr.size()) % (int)mr.size();
            sr += mr[q];
            si += mi[q];
        }
    }
    for(int i = 0; i < n; i++)
    {
        const float zr = (float)(x[i] * std::cos(mixPh)), zi = (float)(-x[i] * std::sin(mixPh));
        mixPh += dph;
        if(mixPh > 2.0 * M_PI)
            mixPh -= 2.0 * M_PI;
        const int old = (mPos - L + (int)mr.size()) % (int)mr.size();
        sr += zr - mr[old];
        si += zi - mi[old];
        mr[mPos] = zr;
        mi[mPos] = zi;
        mPos = (mPos + 1) % (int)mr.size();
        if(++tickCnt >= 8)                          // 2 ms
        {
            tickCnt = 0;
            tick((float)((sr * sr + si * si) / ((double)L * L)), out);
        }
    }
    buf.insert(buf.end(), x, x + n);
    while(buf.size() - bufRd >= (size_t)N)
    {
        frame(out);
        bufRd += step;
    }
    if(bufRd > 0)
    {
        buf.erase(buf.begin(), buf.begin() + bufRd);
        bufRd = 0;
    }
    return out;
}

void DftCwDecoder::frame(std::string &out)
{
    const float c = binMag(bin), lo = binMag(bin - 1), hi = binMag(bin + 1);
    // the noise floor of the bin: the 20th percentile of the last 1.5 s (the original running
    // average only went down from 0.01: with another input level it never fitted)
    hist[histPos] = c;
    histPos = (histPos + 1) % (int)hist.size();
    if(histN < (int)hist.size())
        histN++;
    {
        std::vector<float> h(hist.begin(), hist.begin() + histN);
        std::nth_element(h.begin(), h.begin() + histN / 5, h.end());
        floorMag = std::max(h[histN / 5], 1e-7f);
    }
    // the key: decided by the keying path (tick); here only the frequency (AFC)
    const bool next = down;
    // AFC capture (added): the original AFC moves one bin, only while it already hears the key
    // down - a signal 3 bins (50 Hz) away was never found. Every 0.5 s the bins within +-200 Hz
    // of the start tone are compared (their mean level); the strongest, if 2 x the one in use
    // (and not just its neighbour), is taken.
    if(afc)
    {
        const int span = (int)std::lround(200.0 * N / fs);
        const int b0 = std::max(2, startBin - span), b1 = std::min(N / 2 - 2, startBin + span);
        if((int)capAcc.size() != b1 - b0 + 1)
        {
            capAcc.assign(b1 - b0 + 1, 0.0);
            capN = 0;
        }
        for(int k = b0; k <= b1; k++)
            capAcc[k - b0] += (k == bin) ? c : binMag(k);
        if(++capN >= 32)
        {
            int best = bin;
            double bestV = (bin >= b0 && bin <= b1) ? capAcc[bin - b0] : 0.0;
            const double cur = bestV;
            for(int k = b0; k <= b1; k++)
                if(capAcc[k - b0] > bestV)
                {
                    bestV = capAcc[k - b0];
                    best = k;
                }
            if(std::abs(best - bin) > 1 && bestV > 2.0 * cur)
            {
                bin = best;
                fineHz = best * fs / N;
                std::fill(hist.begin(), hist.end(), 0.0f);
                histPos = histN = 0;
                peakMag = 0.0f;
            }
            std::fill(capAcc.begin(), capAcc.end(), 0.0);
            capN = 0;
        }
    }
    // AFC: only while the key is (and stays) down - the original moved a whole bin to a stronger
    // neighbour; here the peak between the bins (parabola through the three), smoothed, and the
    // bin follows it
    if(afc && down && next && c > 0.0f)
    {
        const float den = lo - 2.0f * c + hi;
        double d = (std::fabs(den) > 1e-12f) ? 0.5 * (lo - hi) / den : 0.0;
        if(c < lo || c < hi)
            d = (lo > hi) ? -1.0 : 1.0;                 // not the peak: a whole bin towards it
        d = std::max(-1.0, std::min(1.0, d));
        fineHz += 0.15 * ((bin + d) * fs / N - fineHz);
        const int nb = (int)std::lround(fineHz * N / fs);
        if(nb >= 2 && nb <= N / 2 - 2)
            bin = nb;
    }
    (void)out;
}

// one 2 ms step of the keying path: the power p of the tone (0.6 dot average)
void DftCwDecoder::tick(float p, std::string &out)
{
    ehist[ePos] = p;
    ePos = (ePos + 1) % (int)ehist.size();
    if(eN < (int)ehist.size())
        eN++;
    if(++eUpd >= 25 || eN < 100)
    {
        // every 50 ms: the noise floor (20th percentile) and the mark level (90th) of the last 3 s
        eUpd = 0;
        std::vector<float> h(ehist.begin(), ehist.begin() + eN);
        std::nth_element(h.begin(), h.begin() + eN / 5, h.end());
        floorP = std::max(h[eN / 5], 1e-20f);
        std::nth_element(h.begin(), h.begin() + eN * 9 / 10, h.end());
        markP = h[eN * 9 / 10];
    }
    // Schmitt trigger around the half amplitude of the mark (a quarter of its power: there the
    // edges of the average of a dot cross - the mark keeps its length), not below the geometric
    // middle of the noise and the mark (weak signals); +-1.5 dB. Never below the trigger level
    // above the noise: no signal - no key (the squelch of DFT)
    const float trig = floorP * (float)std::pow(10.0, trigDb / 10.0);
    const float mid = std::max(0.25f * markP, std::sqrt(floorP * std::max(markP, floorP)));
    const float up = std::max(mid * 1.41f, trig), dn = std::max(mid / 1.41f, floorP * 2.0f);
    // the first 0.5 s: the levels are not known yet - no key
    const bool raw = (eN < 250) ? false : (down ? (p > dn) : (p > up));
    ticksInState++;
    if(raw != down)
    {
        // a change only when it lasts (a quarter of a dot, at least 6 ms): no spikes, no drop-outs
        if(++pend * 2.0 >= std::max(6.0, 0.25 * dotMs))
        {
            const double ms = (ticksInState - pend) * 2.0;
            keyChange(raw, ms, out);
            ticksInState = pend;
            pend = 0;
        }
    }
    else
        pend = 0;
    if(!down)
        gapCheck(out);
}

void DftCwDecoder::keyChange(bool nowDown, double ms, std::string &out)
{
#ifdef DFT_DEBUG
    fprintf(stderr, "%s%.0f(dot %.0f) ", nowDown ? "_" : "#", ms, dotMs);
#endif
    if(!nowDown)
    {
        // a mark has ended: dot or dash (the boundary from the recent marks, see adaptDot)
        symbol += adaptDot(ms) ? '-' : '.';
        charDone = wordDone = false;
    }
    else
        gapCheck(out);                  // the gap that has just ended
    down = nowDown;
}

// the key is up: the character, then the word space, as soon as the gap is long enough
void DftCwDecoder::gapCheck(std::string &out)
{
    const double ms = ticksInState * 2.0;
    if(!charDone && ms > dotMs * 2.0)          // between the element gap (1) and the letter gap (3)
    {
        charDone = true;
        if(!symbol.empty())
            out += lookup(symbol);
        symbol.clear();
    }
    if(!wordDone && ms > dotMs * 5.0)          // between the letter gap (3) and the word gap (7)
    {
        wordDone = true;
        out += ' ';
    }
}

// the speed: the original followed one dot length (15 % per element), the dot / dash boundary
// at 2 dots - starting at 20 WPM it never found 30 WPM (the dashes were taken for dots and made
// the dot longer). Here the last 24 marks are split in two groups (2-means) when they differ
// enough (the longest >= 2 x the shortest): the dots and the dashes; the boundary between them,
// the dot = the mean of the short group and of the long group / 3. Returns true: a dash.
bool DftCwDecoder::adaptDot(double ms)
{
    marks.push_back(ms);
    if(marks.size() > 24)
        marks.pop_front();
    // the groups start from the 20th and the 80th percentile (not the shortest and the longest:
    // one odd long mark - the first one, a drop-out bridged - made a group of its own and the
    // dashes went with the dots)
    std::vector<double> sm(marks.begin(), marks.end());
    std::sort(sm.begin(), sm.end());
    const double lo = sm[sm.size() / 5], hi = sm[sm.size() * 4 / 5];
    bool dash;
    if(marks.size() >= 4 && hi >= 2.0 * lo)
    {
        double a = lo, b = hi;
        for(int it = 0; it < 6; it++)
        {
            const double mid = 0.5 * (a + b);
            double sa = 0.0, sb = 0.0;
            int na = 0, nb = 0;
            for(double m : marks)
            {
                if(m < mid) { sa += m; na++; }
                else        { sb += m; nb++; }
            }
            if(na) a = sa / na;
            if(nb) b = sb / nb;
        }
        dash = ms >= 0.5 * (a + b);
        const double dot = 0.5 * (a + b / 3.0);
        if(dot >= 15.0 && dot <= 150.0)
            dotMs = 0.5 * dot + 0.5 * dotMs;        // the groups are an average already
    }
    else
    {
        dash = ms >= dotMs * 2.0;
        const double dot = dash ? ms / 3.0 : ms;
        if(dot >= 15.0 && dot <= 150.0)
            dotMs = smooth * dot + (1.0 - smooth) * dotMs;
    }
    return dash;
}

std::string DftCwDecoder::lookup(const std::string &s)
{
    static std::map<std::string, std::string> t;
    if(t.empty())
    {
        const char *tab[][2] = {
            { ".-", "A" }, { "-...", "B" }, { "-.-.", "C" }, { "-..", "D" }, { ".", "E" },
            { "..-.", "F" }, { "--.", "G" }, { "....", "H" }, { "..", "I" }, { ".---", "J" },
            { "-.-", "K" }, { ".-..", "L" }, { "--", "M" }, { "-.", "N" }, { "---", "O" },
            { ".--.", "P" }, { "--.-", "Q" }, { ".-.", "R" }, { "...", "S" }, { "-", "T" },
            { "..-", "U" }, { "...-", "V" }, { ".--", "W" }, { "-..-", "X" }, { "-.--", "Y" },
            { "--..", "Z" },
            { ".----", "1" }, { "..---", "2" }, { "...--", "3" }, { "....-", "4" }, { ".....", "5" },
            { "-....", "6" }, { "--...", "7" }, { "---..", "8" }, { "----.", "9" }, { "-----", "0" },
            { ".-.-.-", "." }, { "--..--", "," }, { "..--..", "?" }, { "-..-.", "/" }, { ".----.", "'" },
            { "-.--.-", ")" }, { "---...", ":" }, { "-.-.-.", ";" }, { "-....-", "-" }, { "..--.-", "_" },
            { ".--.-.", "@" }, { "...-..-", "$" }, { "-.-.--", "!" },
            // prosigns (the same codes as '=', '+', '&', '(' - the prosign is what a CW op means)
            { "-...-", "<BT>" }, { ".-.-.", "<AR>" }, { "...-.-", "<SK>" }, { ".-...", "<AS>" },
            { "-.--.", "<KN>" }, { "........", "<HH>" }
        };
        for(auto &e : tab)
            t[e[0]] = e[1];
    }
    auto it = t.find(s);
    return it != t.end() ? it->second : std::string();        // unknown: dropped (as the original)
}
