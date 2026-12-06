// DeepRTTY RTTY decoder: see DeepRttyDecoder.h
#define _USE_MATH_DEFINES
#include "DeepRttyDecoder.h"
#include "onnxruntime/ort_include.h"
#include <cmath>
#include <cstring>
#include <fstream>
#include <sstream>
#include <chrono>
#include <algorithm>
#include <cstdlib>

static const int DEC = 15;              // 48000 / 15 = 3200 S/s
static const int TAPS = 481;            // the low pass at the centre: 700 Hz
static const double WINDOW_S = 12.0;    // decoded each run (the window of the model)
static const double STEP_S = 0.5;       // a run every
static const double FINAL_S = 1.0;      // the last second of the window: provisional
static const double SHIFT_HZ = 170.0;
static const double MODEL_HZ = 800.0;   // the centre the model wants
static const double CENTRE_LO = 300.0, CENTRE_HI = 3200.0;

// ---- deeprtty.onnx.json: the few keys needed (a flat JSON object) -------------------------------

static bool jsonNumber(const std::string &j, const char *key, double &v)
{
    const std::string k = std::string("\"") + key + "\"";
    size_t p = j.find(k);
    if(p == std::string::npos)
        return false;
    p = j.find(':', p + k.size());
    if(p == std::string::npos)
        return false;
    v = std::atof(j.c_str() + p + 1);
    return true;
}

static bool jsonString(const std::string &j, const char *key, std::string &v)
{
    const std::string k = std::string("\"") + key + "\"";
    size_t p = j.find(k);
    if(p == std::string::npos)
        return false;
    p = j.find('"', j.find(':', p + k.size()) + 1);
    const size_t e = j.find('"', p + 1);
    if(p == std::string::npos || e == std::string::npos)
        return false;
    v = j.substr(p + 1, e - p - 1);
    return true;
}

// windowed sinc (Blackman), gain 1 at 0 Hz; fc in cycles per sample
static std::vector<float> lowpass(int taps, double fc)
{
    std::vector<float> h(taps);
    double sum = 0.0;
    for(int k = 0; k < taps; k++)
    {
        const int m = k - taps / 2;
        const double s = (m == 0) ? 2.0 * fc : std::sin(2.0 * M_PI * fc * m) / (M_PI * m);
        const double w = 0.42 - 0.5 * std::cos(2.0 * M_PI * k / (taps - 1)) + 0.08 * std::cos(4.0 * M_PI * k / (taps - 1));
        h[k] = (float)(s * w);
        sum += h[k];
    }
    for(float &v : h)
        v = (float)(v / sum);
    return h;
}

// ------------------------------------------------------------------------------------------------

DeepRttyDecoder::DeepRttyDecoder()
    : api(0), env(0), opts(0), session(0), mem(0), blank(32), rate(3200), fftLen(128), winLen(96), hop(24),
      outHop(48), bins(13), bin0(26), qNoise(0.25), qRef(0.9), relSilent(0.01), rayleigh(0.7585276164409321),
      minRelPeak(0.001), minNoise(1e-5), invert(false), usos(true), fc(2210.0),
      histPos(0), phase(0), mixPh(0.0), upPh(0.0), ringPos(0), total(0), sinceRun(0), committedUntil(0),
      figs(false), lastRunMs(0.0f), level(-99.0f)
{
    h = lowpass(TAPS, 700.0 / 48000.0);
    hr.assign(2 * TAPS, 0.0f);
    hi.assign(2 * TAPS, 0.0f);
}

DeepRttyDecoder::~DeepRttyDecoder()
{
    freeAll();
}

void DeepRttyDecoder::freeAll()
{
    if(!api)
        return;
    if(session) api->ReleaseSession(session);
    if(opts) api->ReleaseSessionOptions(opts);
    if(mem) api->ReleaseMemoryInfo(mem);
    if(env) api->ReleaseEnv(env);
    session = 0;
    opts = 0;
    mem = 0;
    env = 0;
}

bool DeepRttyDecoder::init(GetApiBaseFn getApiBase, const std::string &modelPath,
                           const std::string &metaPath, std::string &error)
{
    freeAll();
    std::ifstream f(metaPath.c_str());
    if(!f)
    {
        error = "no " + metaPath;
        return false;
    }
    std::stringstream ss;
    ss << f.rdbuf();
    const std::string j = ss.str();
    double v;
    std::string norm;
    if(!jsonNumber(j, "blank_index", v))
    {
        error = "deeprtty.onnx.json: no blank_index";
        return false;
    }
    blank = (int)v;
    if(jsonNumber(j, "sample_rate", v)) rate = (int)v;
    if(jsonNumber(j, "fft_length", v)) fftLen = (int)v;
    if(jsonNumber(j, "win_length", v)) winLen = (int)v;
    if(jsonNumber(j, "hop_length", v)) hop = (int)v;
    if(jsonNumber(j, "output_hop_length", v)) outHop = (int)v;
    jsonNumber(j, "noise_level_quantile", qNoise);
    jsonNumber(j, "silent_frame_reference_quantile", qRef);
    jsonNumber(j, "silent_frame_relative_level", relSilent);
    jsonNumber(j, "noise_level_rayleigh_factor", rayleigh);
    jsonNumber(j, "noise_level_min_relative_to_peak", minRelPeak);
    jsonNumber(j, "noise_level_min", minNoise);
    double fmin = 650.0, fmax = 950.0, baud = 45.45, shift = 170.0, centre = 800.0;
    jsonNumber(j, "spectrogram_min_freq_hz", fmin);
    jsonNumber(j, "spectrogram_max_freq_hz", fmax);
    jsonNumber(j, "rtty_baud", baud);
    jsonNumber(j, "rtty_shift_hz", shift);
    jsonNumber(j, "rtty_center_hz", centre);
    jsonString(j, "normalization", norm);
    inName = "spectrogram";
    outName = "log_probs";
    jsonString(j, "onnx_input_name", inName);
    jsonString(j, "onnx_output_name", outName);
    const double binHz = (double)rate / fftLen;
    bin0 = (int)std::ceil(fmin / binHz);
    const int bin1 = (int)std::floor(fmax / binHz) + 1;
    bins = bin1 - bin0;
    if(rate != 3200 || (fftLen & (fftLen - 1)) || winLen > fftLen || norm != "noise_q25_active_log1p"
       || std::fabs(centre - MODEL_HZ) > 0.5 || std::fabs(shift - SHIFT_HZ) > 0.5)
    {
        error = "deeprtty.onnx.json: an unsupported model (sample rate / FFT / normalization / centre)";
        return false;
    }
    if(jsonNumber(j, "spectrogram_frequency_bins", v) && (int)v != bins)
    {
        error = "deeprtty.onnx.json: the frequency bins do not match";
        return false;
    }
    const OrtApiBase *base = getApiBase ? getApiBase() : 0;
    api = base ? base->GetApi(ORT_API_VERSION) : 0;
    if(!api)
    {
        error = "ONNX Runtime: onnxruntime 1.20 or newer needed (the model is ONNX IR 10)";
        return false;
    }
    auto ok = [&](OrtStatus *st) {
        if(!st)
            return true;
        error = std::string("ONNX Runtime: ") + api->GetErrorMessage(st);
        api->ReleaseStatus(st);
        return false;
    };
    if(!ok(api->CreateEnv(ORT_LOGGING_LEVEL_WARNING, "DeepRTTY", &env))) return false;
    if(!ok(api->CreateSessionOptions(&opts))) return false;
    if(!ok(api->SetIntraOpNumThreads(opts, 2))) return false;
    if(!ok(api->SetInterOpNumThreads(opts, 1))) return false;
    if(!ok(api->SetSessionGraphOptimizationLevel(opts, ORT_ENABLE_ALL))) return false;
#ifdef _WIN32
    std::wstring wpath;
    {
        const int n = MultiByteToWideChar(CP_UTF8, 0, modelPath.c_str(), -1, 0, 0);
        wpath.resize(n > 0 ? n : 1);
        MultiByteToWideChar(CP_UTF8, 0, modelPath.c_str(), -1, &wpath[0], n);
    }
    if(!ok(api->CreateSession(env, wpath.c_str(), opts, &session))) { session = 0; return false; }
#else
    if(!ok(api->CreateSession(env, modelPath.c_str(), opts, &session))) { session = 0; return false; }
#endif
    if(!ok(api->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &mem))) return false;
    // the window of the STFT: a periodic Hann of winLen in the middle of fftLen
    win.assign(fftLen, 0.0f);
    const int off = (fftLen - winLen) / 2;
    for(int i = 0; i < winLen; i++)
        win[off + i] = (float)(0.5 - 0.5 * std::cos(2.0 * M_PI * i / winLen));
    reset();
    return true;
}

void DeepRttyDecoder::reset()
{
    std::fill(hr.begin(), hr.end(), 0.0f);
    std::fill(hi.begin(), hi.end(), 0.0f);
    histPos = phase = 0;
    ring.assign((size_t)(WINDOW_S * rate), 0.0f);
    ringPos = 0;
    total = 0;
    sinceRun = 0;
    committedUntil = 0;
    recent.clear();
    figs = false;
    prov.clear();
    level = -99.0f;
}

void DeepRttyDecoder::setCentre(double hz)
{
    hz = std::max(CENTRE_LO, std::min(CENTRE_HI, hz));
    if(std::fabs(hz - fc) > 50.0)
    {
        // another signal: the window from now on (no characters of the mix of the two)
        std::fill(ring.begin(), ring.end(), 0.0f);
        committedUntil = total;
        recent.clear();
        prov.clear();
    }
    fc = hz;
}

std::string DeepRttyDecoder::process(const float *x, int n)
{
    std::string out;
    const long long step = (long long)(STEP_S * rate);
    const double dMix = 2.0 * M_PI / 48000.0, dUp = 2.0 * M_PI * MODEL_HZ / rate;
    for(int i = 0; i < n; i++)
    {
        // the signal: mixed down by its centre, 3200 S/s, up to 800 Hz
        mixPh += dMix * fc;
        if(mixPh > 2.0 * M_PI)
            mixPh -= 2.0 * M_PI;
        hr[histPos] = hr[histPos + TAPS] = (float)(x[i] * std::cos(mixPh));
        hi[histPos] = hi[histPos + TAPS] = (float)(-x[i] * std::sin(mixPh));
        if(++histPos >= TAPS)
            histPos = 0;
        if(++phase < DEC)
            continue;
        phase = 0;
        const float *pr = &hr[histPos], *pi = &hi[histPos];
        float yr = 0.0f, yi = 0.0f;
        for(int k = 0; k < TAPS; k++)
        {
            yr += h[k] * pr[k];
            yi += h[k] * pi[k];
        }
        if(invert)
            yi = -yi;                       // the spectrum mirrored: mark and space swapped
        upPh += dUp;
        if(upPh > 2.0 * M_PI)
            upPh -= 2.0 * M_PI;
        ring[ringPos] = (float)(yr * std::cos(upPh) - yi * std::sin(upPh));
        ringPos = (ringPos + 1) % ring.size();
        total++;
        if(++sinceRun >= step)
        {
            sinceRun = 0;
            out += run();
        }
    }
    return out;
}

// in-place radix-2 FFT
void DeepRttyDecoder::fft(std::vector<float> &r, std::vector<float> &i)
{
    const int N = (int)r.size();
    for(int a = 1, b = 0; a < N; a++)
    {
        int bit = N >> 1;
        for(; b & bit; bit >>= 1)
            b ^= bit;
        b ^= bit;
        if(a < b)
        {
            std::swap(r[a], r[b]);
            std::swap(i[a], i[b]);
        }
    }
    for(int len = 2; len <= N; len <<= 1)
    {
        const double ang = -2.0 * M_PI / len;
        const double wr0 = std::cos(ang), wi0 = std::sin(ang);
        for(int s = 0; s < N; s += len)
        {
            double wr = 1.0, wi = 0.0;
            for(int k = 0; k < len / 2; k++)
            {
                const int a = s + k, b = s + k + len / 2;
                const float tr = (float)(r[b] * wr - i[b] * wi), ti = (float)(r[b] * wi + i[b] * wr);
                r[b] = r[a] - tr;
                i[b] = i[a] - ti;
                r[a] += tr;
                i[a] += ti;
                const double t = wr * wr0 - wi * wi0;
                wi = wr * wi0 + wi * wr0;
                wr = t;
            }
        }
    }
}

// ITA2 -> text: letters / figures; CR, LF -> '\n'; USOS: letters after a space
std::string DeepRttyDecoder::ita2(const std::vector<int> &codes, bool &fig) const
{
    static const char LET[32] = { 0, 'E', '\n', 'A', ' ', 'S', 'I', 'U', '\n', 'D', 'R', 'J', 'N', 'F', 'C', 'K',
                                  'T', 'Z', 'L', 'W', 'H', 'Y', 'P', 'Q', 'O', 'B', 'G', 0, 'M', 'X', 'V', 0 };
    static const char FIG[32] = { 0, '3', '\n', '-', ' ', 0, '8', '7', '\n', '$', '4', '\'', ',', '!', ':', '(',
                                  '5', '"', ')', '2', '#', '6', '0', '1', '9', '?', '&', 0, '.', '/', ';', 0 };
    std::string s;
    for(int c : codes)
    {
        if(c == 31)
            fig = false;                    // LTRS
        else if(c == 27)
            fig = true;                     // FIGS
        else if(c > 0 && c < 32)
        {
            const char ch = fig ? FIG[c] : LET[c];
            if(ch)
                s += ch;
            if(c == 4 && usos)
                fig = false;
        }
    }
    return s;
}

std::string DeepRttyDecoder::run()
{
    const auto t0 = std::chrono::steady_clock::now();
    const int W = (int)ring.size();
    std::vector<float> a(W);
    double e = 0.0;
    int nz = 0;
    for(int k = 0; k < W; k++)
    {
        a[k] = ring[(ringPos + k) % W];
        if(a[k] != 0.0f)
        {
            e += (double)a[k] * a[k];
            nz++;
        }
    }
    // the level to rms 0.1 (the model's own normalization makes it hardly matter; its absolute
    // noise floor 1e-5 is for audio of about this level)
    const double rms = nz ? std::sqrt(e / nz) : 0.0;
    const float g = (rms > 1e-12) ? (float)std::min(0.1 / rms, 1e8) : 1.0f;
    // reflect padding of fftLen / 2 at both ends (torch.stft center=True)
    const int pad = fftLen / 2;
    std::vector<float> xp(W + 2 * pad);
    for(int k = 0; k < W; k++)
        xp[pad + k] = a[k] * g;
    for(int k = 0; k < pad; k++)
    {
        xp[pad - 1 - k] = xp[pad + 1 + k];
        xp[pad + W + k] = xp[pad + W - 2 - k];
    }
    const int frames = 1 + ((int)xp.size() - fftLen) / hop;
    spec.assign((size_t)frames * bins, 0.0f);
    re.resize(fftLen);
    im.resize(fftLen);
    for(int fr = 0; fr < frames; fr++)
    {
        const float *s = &xp[(size_t)fr * hop];
        for(int k = 0; k < fftLen; k++)
        {
            re[k] = s[k] * win[k];
            im[k] = 0.0f;
        }
        fft(re, im);
        float *row = &spec[(size_t)fr * bins];
        for(int b = 0; b < bins; b++)
            row[b] = std::sqrt(re[bin0 + b] * re[bin0 + b] + im[bin0 + b] * im[bin0 + b]);
    }
    // the level, as the CW decoder: the contrast of each tone - its level keyed (90th percentile)
    // against not keyed (25th) over the last 3 s - of the mark and the space, the weaker one, dB.
    // Noise alone: about 9 dB (Rayleigh), a clean signal 20 .. 40 dB
    {
        const int nLast = std::min(frames, (int)(3.0 * rate / hop));
        const double binHz = (double)rate / fftLen;
        const int bm = (int)std::lround((MODEL_HZ - SHIFT_HZ / 2) / binHz) - bin0;
        const int bs = (int)std::lround((MODEL_HZ + SHIFT_HZ / 2) / binHz) - bin0;
        double c[2];
        for(int t = 0; t < 2; t++)
        {
            const int b = t ? bs : bm;
            std::vector<float> v;
            v.reserve(nLast);
            for(int fr = frames - nLast; fr < frames; fr++)
            {
                const float *row = &spec[(size_t)fr * bins];
                float m = row[b];
                if(b > 0) m = std::max(m, row[b - 1]);
                if(b + 1 < bins) m = std::max(m, row[b + 1]);
                v.push_back(m);
            }
            const size_t i25 = v.size() / 4, i90 = v.size() * 9 / 10;
            std::nth_element(v.begin(), v.begin() + i25, v.end());
            const float p25 = v[i25];
            std::nth_element(v.begin(), v.begin() + i90, v.end());
            const float p90 = v[i90];
            c[t] = (p25 > 1e-12f) ? 20.0 * std::log10(p90 / p25) : 0.0;
        }
        level = (float)std::min(c[0], c[1]);
    }
    // the noise level: the 25 % quantile of the magnitudes of the active frames (not the silent
    // ones before the start), over the Rayleigh factor; log1p of the magnitude over it
    {
        std::vector<float> fl(frames), tmp(bins);
        const int fRank = (int)std::floor(qNoise * (bins - 1));
        float peak = 0.0f;
        for(int fr = 0; fr < frames; fr++)
        {
            const float *row = &spec[(size_t)fr * bins];
            std::copy(row, row + bins, tmp.begin());
            std::nth_element(tmp.begin(), tmp.begin() + fRank, tmp.end());
            fl[fr] = tmp[fRank];
            peak = std::max(peak, *std::max_element(row, row + bins));
        }
        std::vector<float> fls(fl);
        const int rRank = (int)std::floor(qRef * (frames - 1));
        std::nth_element(fls.begin(), fls.begin() + rRank, fls.end());
        const float ref = fls[rRank] * (float)relSilent;
        std::vector<float> src;
        src.reserve(spec.size());
        for(int fr = 0; fr < frames; fr++)
            if(fl[fr] >= ref)
                src.insert(src.end(), spec.begin() + (size_t)fr * bins, spec.begin() + (size_t)(fr + 1) * bins);
        if(src.empty())
            src = spec;
        const size_t rank = (size_t)std::floor(qNoise * (src.size() - 1));
        std::nth_element(src.begin(), src.begin() + rank, src.end());
        const double noise = std::max(std::max((double)src[rank] / rayleigh, (double)peak * minRelPeak), minNoise);
        for(float &v : spec)
            v = (float)std::log1p(v / noise);
    }
    // the model
    std::string out;
    const int64_t shape[4] = { 1, 1, frames, bins };
    OrtValue *in = 0, *res = 0;
    OrtStatus *st = api->CreateTensorWithDataAsOrtValue(mem, spec.data(), spec.size() * sizeof(float), shape, 4,
                                                        ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &in);
    if(!st)
    {
        const char *inN[1] = { inName.c_str() };
        const char *outN[1] = { outName.c_str() };
        st = api->Run(session, 0, inN, (const OrtValue *const *)&in, 1, outN, 1, &res);
    }
    if(st)
    {
        api->ReleaseStatus(st);
        if(in) api->ReleaseValue(in);
        return out;
    }
    float *lp = 0;
    OrtTensorTypeAndShapeInfo *info = 0;
    int64_t dims[3] = { 0, 0, 0 };
    size_t nd = 0;
    auto okSt = [this](OrtStatus *s) {
        if(!s)
            return true;
        api->ReleaseStatus(s);
        return false;
    };
    if(okSt(api->GetTensorMutableData(res, (void **)&lp)) && okSt(api->GetTensorTypeAndShape(res, &info)))
    {
        if(okSt(api->GetDimensionsCount(info, &nd)) && nd == 3 && !okSt(api->GetDimensions(info, dims, 3)))
            nd = 0;
        api->ReleaseTensorTypeAndShapeInfo(info);
    }
    const int T = (int)dims[1], C = (int)dims[2];
    const long long winStart = total - W;
    const long long finalEnd = total - (long long)(FINAL_S * rate);
    const long long tol = (long long)std::lround(0.45 * 7.5 / 45.45 * rate);   // 0.45 character
    std::vector<int> fin, pv;
    if(lp && nd == 3 && T > 0 && C == blank + 1)
    {
        // best path; a character: a run of the same class, its time the middle of the run
        int t = 0;
        while(t < T)
        {
            const float *row = lp + (size_t)t * C;
            const int k = (int)(std::max_element(row, row + C) - row);
            int u = t + 1;
            while(u < T)
            {
                const float *r2 = lp + (size_t)u * C;
                if((int)(std::max_element(r2, r2 + C) - r2) != k)
                    break;
                u++;
            }
            if(k != blank)
            {
                const long long ts = winStart + std::llround((t + u - 1) * 0.5 * outHop);
                bool seen = false;
                for(const auto &c : recent)
                    if(c.first == k && std::llabs(c.second - ts) <= tol)
                    {
                        seen = true;
                        break;
                    }
                if(!seen && ts >= committedUntil)
                {
                    if(ts < finalEnd)
                    {
                        fin.push_back(k);
                        recent.push_back(std::make_pair(k, ts));
                    }
                    else
                        pv.push_back(k);
                }
            }
            t = u;
        }
    }
    api->ReleaseValue(res);
    api->ReleaseValue(in);
    if(finalEnd > committedUntil)
        committedUntil = finalEnd;
    while(!recent.empty() && recent.front().second < committedUntil - 3 * tol)
        recent.erase(recent.begin());
    out = ita2(fin, figs);
    bool f2 = figs;
    prov = ita2(pv, f2);
    lastRunMs = (float)std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return out;
}
