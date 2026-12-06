// CW decoder core: see CwDecCore.h
#define _USE_MATH_DEFINES
#include "CwDecCore.h"
#include "ggmorse/ggmorse.h"
#include "DftCwDecoder.h"
#include "DeepCwDecoder.h"
#include <cmath>
#include <cstring>
#include <algorithm>

static const int DEC = 12;              // 48 kHz -> 4 kHz
static const int TAPS = 241;
static const int ENV_LEN = 300;         // 3 s of 10 ms values

CwDecCore::CwDecCore()
    : dft(new DftCwDecoder(4000.0, 256)), deep(new DeepCwDecoder), type(GGM), cwPitch(600.0f), dftStart(0.0f), pitchSet(-1.0f), sqlDb(0.0f), pitchNow(0.0f), wpmNow(0.0f), contrast(0.0f),
      histPos(0), phase(0), bufRd(0), ph(0.0), zr(0.0), zi(0.0), envCnt(0), envAcc(0.0),
      env(ENV_LEN, 0.0f), envPos(0)
{
    h.resize(TAPS);
    double sum = 0.0;
    const double fc = 1500.0 / 48000.0;
    for(int k = 0; k < TAPS; k++)
    {
        const int m = k - TAPS / 2;
        const double s = (m == 0) ? 2.0 * fc : std::sin(2.0 * M_PI * fc * m) / (M_PI * m);
        const double w = 0.42 - 0.5 * std::cos(2.0 * M_PI * k / (TAPS - 1)) + 0.08 * std::cos(4.0 * M_PI * k / (TAPS - 1));
        h[k] = (float)(s * w);
        sum += h[k];
    }
    for(float &v : h)
        v = (float)(v / sum);
    hist.assign(2 * TAPS, 0.0f);
    makeGg();
}

CwDecCore::~CwDecCore()
{
}

void CwDecCore::makeGg()
{
    GGMorse::Parameters p = GGMorse::getDefaultParameters();
    p.sampleRateInp = 4000.0f;
    p.sampleRateOut = 4000.0f;
    p.samplesPerFrame = GGMorse::kDefaultSamplesPerFrame;
    p.sampleFormatInp = GGMORSE_SAMPLE_FORMAT_F32;
    p.sampleFormatOut = GGMORSE_SAMPLE_FORMAT_F32;
    gg.reset(new GGMorse(p));
    GGMorse::ParametersDecode d = GGMorse::getDefaultParametersDecode();
    d.frequency_hz = pitchSet;
    d.frequencyRangeMin_hz = 300.0f;
    d.frequencyRangeMax_hz = 1200.0f;
    d.speed_wpm = -1.0f;
    gg->setParametersDecode(d);
}

bool CwDecCore::initDeep(void *getApiBase, const std::string &model, const std::string &meta, std::string &error)
{
    return deep->init((DeepCwDecoder::GetApiBaseFn)getApiBase, model, meta, error);
}

bool CwDecCore::deepReady() const
{
    return deep->ready();
}

std::string CwDecCore::provisional() const
{
    return type == DEEP ? deep->provisional() : std::string();
}

void CwDecCore::setType(int t)
{
    if(t == type)
        return;
    type = t;
    reset();
}

void CwDecCore::setPitch(float hz)
{
    // DFT: a fixed tone (the one given), or AFC starting from the CW pitch
    const float start = (hz > 0.0f) ? hz : cwPitch;
    dft->setAfc(hz <= 0.0f);
    if(std::fabs(start - dftStart) > 0.5f)
    {
        dftStart = start;
        dft->setPitch(start);
    }
    const float v = (hz > 0.0f) ? hz : -1.0f;
    if(v == pitchSet)
        return;
    pitchSet = v;
    GGMorse::ParametersDecode d = GGMorse::getDefaultParametersDecode();
    d.frequency_hz = pitchSet;
    d.frequencyRangeMin_hz = 300.0f;
    d.frequencyRangeMax_hz = 1200.0f;
    d.speed_wpm = -1.0f;
    gg->setParametersDecode(d);
}

void CwDecCore::reset()
{
    std::fill(hist.begin(), hist.end(), 0.0f);
    histPos = phase = 0;
    buf.clear();
    bufRd = 0;
    std::fill(env.begin(), env.end(), 0.0f);
    envPos = 0;
    envCnt = 0;
    envAcc = 0.0;
    zr = zi = 0.0;
    makeGg();
    dft->reset();
    if(deep->ready())
        deep->reset();
}

std::string CwDecCore::process(const float *x, int n)
{
    // 48 -> 4 kHz; the tone envelope at the pitch (the one set, or the one found)
    const float fTone = (pitchSet > 0.0f) ? pitchSet : (pitchNow > 0.0f ? pitchNow : 600.0f);
    const size_t fresh0 = buf.size();     // DFT: the new 4 kHz samples from here
    const double dph = 2.0 * M_PI * fTone / 4000.0;
    const double a = 1.0 - std::exp(-2.0 * M_PI * 25.0 / 4000.0);       // 25 Hz envelope
    for(int i = 0; i < n; i++)
    {
        hist[histPos] = hist[histPos + TAPS] = x[i];
        if(++histPos >= TAPS)
            histPos = 0;
        if(++phase < DEC)
            continue;
        phase = 0;
        const float *p = &hist[histPos];    // oldest .. newest
        float y = 0.0f;
        for(int k = 0; k < TAPS; k++)
            y += h[k] * p[k];
        // GGM with the tone given (AUTO off): a band pass of 80 Hz around it first (two biquads) -
        // tested: at SNR 3 dB the errors 19 .. 37 % -> 0 .. 10 %. Not with AUTO: the decoder must
        // see the band to find a tone.
        if(type == GGM && pitchSet > 0.0f)
        {
            if(std::fabs(bpHz - pitchSet) > 1.0f)
            {
                bpHz = pitchSet;
                const double w = 2.0 * M_PI * bpHz / 4000.0, q = bpHz / 80.0, al = std::sin(w) / (2.0 * q), a0 = 1.0 + al;
                bpB0 = al / a0;
                bpA1 = -2.0 * std::cos(w) / a0;
                bpA2 = (1.0 - al) / a0;
                bpZ[0][0] = bpZ[0][1] = bpZ[1][0] = bpZ[1][1] = 0.0;
            }
            double v = y;
            for(int s = 0; s < 2; s++)
            {
                const double o = bpB0 * v + bpZ[s][0];
                bpZ[s][0] = -bpA1 * o + bpZ[s][1];
                bpZ[s][1] = -bpB0 * v - bpA2 * o;
                v = o;
            }
            y = (float)v;
        }
        buf.push_back(y);
        // envelope
        ph += dph;
        if(ph > 2.0 * M_PI)
            ph -= 2.0 * M_PI;
        zr += a * (y * std::cos(ph) - zr);
        zi += a * (-y * std::sin(ph) - zi);
        envAcc += zr * zr + zi * zi;
        if(++envCnt >= 40)
        {
            env[envPos] = (float)(envAcc / envCnt);
            envPos = (envPos + 1) % ENV_LEN;
            envAcc = 0.0;
            envCnt = 0;
        }
    }
    // squelch: the contrast of the tone over the last 3 s
    {
        std::vector<float> e(env);
        const size_t i25 = ENV_LEN / 4, i90 = ENV_LEN * 9 / 10;
        std::nth_element(e.begin(), e.begin() + i25, e.end());
        const float lo = e[i25];
        std::nth_element(e.begin(), e.begin() + i90, e.end());
        const float hi = e[i90];
        contrast = (lo > 0.0f && hi > 0.0f) ? (float)(10.0 * std::log10(hi / lo)) : 0.0f;
    }
    std::string out;
    if(type == DEEP)
    {
        buf.clear();
        bufRd = 0;
        out = deep->process(x, n);
        pitchNow = deep->pitch();
        wpmNow = 0.0f;                  // the model does not tell the speed
        return out;
    }
    if(type == DFT)
    {
        // DFT: no squelch after it - the level (dB) is its trigger threshold above the noise
        dft->setTrigger(sqlDb);
        out = dft->process(buf.data() + fresh0, (int)(buf.size() - fresh0));
        buf.clear();
        bufRd = 0;
        pitchNow = (float)dft->pitch();
        wpmNow = (float)dft->wpm();
        return out;
    }
    // the decoder takes what it asks for, or nothing
    gg->decode([this](void *data, uint32_t nBytes) -> uint32_t {
        const size_t want = nBytes / sizeof(float);
        if(buf.size() - bufRd < want)
            return 0;
        std::memcpy(data, &buf[bufRd], want * sizeof(float));
        bufRd += want;
        return (uint32_t)(want * sizeof(float));
    });
    if(bufRd > 0)
    {
        buf.erase(buf.begin(), buf.begin() + bufRd);
        bufRd = 0;
    }
    GGMorse::TxRx rx;
    if(gg->takeRxData(rx) > 0)
        out.assign(rx.begin(), rx.end());
    const GGMorse::Statistics &st = gg->getStatistics();
    pitchNow = st.estimatedPitch_Hz;
    wpmNow = st.estimatedSpeed_wpm;
    if(sqlDb > 0.0f && contrast < sqlDb)
        out.clear();                    // squelched: noise
    return out;
}
