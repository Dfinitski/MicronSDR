// "DeepCW" CW decoder: see DeepCwDecoder.h
#define _USE_MATH_DEFINES
#include "DeepCwDecoder.h"
#include "onnxruntime/ort_include.h"
#include <cmath>
#include <cstring>
#include <fstream>
#include <sstream>
#include <chrono>
#include <algorithm>
#include <cstdlib>
#include <cstdio>

static const int DEC = 15;              // 48000 / 15 = 3200 Hz
static const int TAPS = 361;
#ifndef DEEPCW_WINDOW_S
#define DEEPCW_WINDOW_S 3.0
#endif
static const double WINDOW_S = DEEPCW_WINDOW_S;     // decoded each run
static const double SAME_S = 0.15;      // the same character this near: the one already out
static const double STEP_S = 0.25;      // a run every
static const double FINAL_S = 1.0;      // the last second of the window: provisional

// ---- model.onnx.json: the few keys needed (a flat JSON object) ---------------------------------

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

static bool jsonChars(const std::string &j, std::vector<std::string> &v)
{
    size_t p = j.find("\"chars\"");
    if(p == std::string::npos)
        return false;
    p = j.find('[', p);
    const size_t e = j.find(']', p);
    if(p == std::string::npos || e == std::string::npos)
        return false;
    v.clear();
    size_t q = p;
    while(true)
    {
        const size_t a = j.find('"', q + 1);
        if(a == std::string::npos || a > e)
            break;
        size_t b = a + 1;
        std::string s;
        while(b < j.size() && j[b] != '"')
        {
            if(j[b] == '\\' && b + 1 < j.size())
                b++;
            s += j[b++];
        }
        v.push_back(s);
        q = b;
    }
    return !v.empty();
}

// ------------------------------------------------------------------------------------------------

DeepCwDecoder::DeepCwDecoder()
    : api(0), env(0), opts(0), session(0), mem(0), blank(41), rate(3200), fftLen(256), hop(48),
      bins(65), bin0(32), histPos(0), phase(0), ringPos(0), total(0), sinceRun(0), committedUntil(0), lastCharTs(-1), spacePending(false),
      pitchHz(0.0f), lastRunMs(0.0f)
{
    // 48 kHz -> 3200 Hz: low pass 1625 Hz (Blackman); what aliases into 400 .. 1200 Hz (2000 ..
    // 2800 Hz) is in the stop band
    h.resize(TAPS);
    double sum = 0.0;
    const double fc = 1625.0 / 48000.0;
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
}

DeepCwDecoder::~DeepCwDecoder()
{
    freeAll();
}

void DeepCwDecoder::freeAll()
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

bool DeepCwDecoder::init(GetApiBaseFn getApiBase, const std::string &modelPath,
                         const std::string &metaPath, std::string &error)
{
    freeAll();
    // the metadata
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
    if(!jsonChars(j, chars) || !jsonNumber(j, "blank_index", v))
    {
        error = "model.onnx.json: no chars / blank_index";
        return false;
    }
    blank = (int)v;
    if(jsonNumber(j, "sample_rate", v)) rate = (int)v;
    if(jsonNumber(j, "fft_length", v)) fftLen = (int)v;
    if(jsonNumber(j, "hop_length", v)) hop = (int)v;
    double fmin = 400.0, fmax = 1200.0;
    jsonNumber(j, "spectrogram_min_freq_hz", fmin);
    jsonNumber(j, "spectrogram_max_freq_hz", fmax);
    jsonString(j, "normalization", norm);
    inName = "spectrogram";
    outName = "log_probs";
    jsonString(j, "onnx_input_name", inName);
    jsonString(j, "onnx_output_name", outName);
    const double binHz = (double)rate / fftLen;
    bin0 = (int)std::ceil(fmin / binHz);
    const int bin1 = (int)std::floor(fmax / binHz) + 1;
    bins = bin1 - bin0;
    if(rate != 3200 || fftLen != 256 || (fftLen & (fftLen - 1)) || norm != "log1p")
    {
        error = "model.onnx.json: an unsupported model (sample rate / FFT / normalization)";
        return false;
    }
    if(jsonNumber(j, "spectrogram_frequency_bins", v) && (int)v != bins)
    {
        error = "model.onnx.json: the frequency bins do not match";
        return false;
    }
    // ONNX Runtime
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
    if(!ok(api->CreateEnv(ORT_LOGGING_LEVEL_WARNING, "DeepCW", &env))) return false;
    if(!ok(api->CreateSessionOptions(&opts))) return false;
    if(!ok(api->SetIntraOpNumThreads(opts, 2))) return false;
    if(!ok(api->SetInterOpNumThreads(opts, 1))) return false;
    if(!ok(api->SetSessionGraphOptimizationLevel(opts, ORT_ENABLE_ALL))) return false;
#ifdef _WIN32
    std::wstring wpath;
    {
        // UTF-8 -> UTF-16 (the path of the program may have non-ASCII characters)
        const int n = MultiByteToWideChar(CP_UTF8, 0, modelPath.c_str(), -1, 0, 0);
        wpath.resize(n > 0 ? n : 1);
        MultiByteToWideChar(CP_UTF8, 0, modelPath.c_str(), -1, &wpath[0], n);
    }
    if(!ok(api->CreateSession(env, wpath.c_str(), opts, &session))) { session = 0; return false; }
#else
    if(!ok(api->CreateSession(env, modelPath.c_str(), opts, &session))) { session = 0; return false; }
#endif
    if(!ok(api->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &mem))) return false;
    win.resize(fftLen);
    for(int i = 0; i < fftLen; i++)
        win[i] = (float)(0.5 - 0.5 * std::cos(2.0 * M_PI * i / fftLen));    // periodic Hann
    reset();
    return true;
}

void DeepCwDecoder::reset()
{
    std::fill(hist.begin(), hist.end(), 0.0f);
    histPos = phase = 0;
    ring.assign((size_t)(WINDOW_S * rate), 0.0f);
    ringPos = 0;
    total = 0;
    sinceRun = 0;
    committedUntil = 0;
    recent.clear();
    lastCharTs = -1;
    spacePending = false;
    prov.clear();
    spread.clear();
    pitchHz = 0.0f;
}

std::string DeepCwDecoder::process(const float *x, int n)
{
    std::string out;
    if(!session)
        return out;
    const long long step = (long long)(STEP_S * rate);
    for(int i = 0; i < n; i++)
    {
        hist[histPos] = hist[histPos + TAPS] = x[i];
        if(++histPos >= TAPS)
            histPos = 0;
        if(++phase < DEC)
            continue;
        phase = 0;
        const float *p = &hist[histPos];
        float y = 0.0f;
        for(int k = 0; k < TAPS; k++)
            y += h[k] * p[k];
        ring[ringPos] = y;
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
void DeepCwDecoder::fft(std::vector<float> &r, std::vector<float> &i) const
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
        const float wr0 = (float)std::cos(ang), wi0 = (float)std::sin(ang);
        for(int s = 0; s < N; s += len)
        {
            float wr = 1.0f, wi = 0.0f;
            for(int k = 0; k < len / 2; k++)
            {
                const int a = s + k, b = s + k + len / 2;
                const float tr = r[b] * wr - i[b] * wi, ti = r[b] * wi + i[b] * wr;
                r[b] = r[a] - tr;
                i[b] = i[a] - ti;
                r[a] += tr;
                i[a] += ti;
                const float t = wr * wr0 - wi * wi0;
                wi = wr * wi0 + wi * wr0;
                wr = t;
            }
        }
    }
}

std::string DeepCwDecoder::run()
{
    const auto t0 = std::chrono::steady_clock::now();
    const int W = (int)ring.size();
    // the window, oldest first (zeros before the start), its level to rms 0.03 (the model hardly
    // depends on the level; this keeps it in the range it was trained with)
    std::vector<float> a(W);
    for(int k = 0; k < W; k++)
        a[k] = ring[(ringPos + k) % W];
    double e = 0.0;
    for(float v : a)
        e += (double)v * v;
    const double rms = std::sqrt(e / W);
    const float g = (rms > 1e-9) ? (float)std::min(0.03 / rms, 1e6) : 1.0f;
    // reflect padding of fftLen / 2 at both ends (as the examples of the model)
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
    std::vector<double> binSum(bins, 0.0), binSq(bins, 0.0);
    for(int fr = 0; fr < frames; fr++)
    {
        const float *s = &xp[fr * hop];
        for(int k = 0; k < fftLen; k++)
        {
            re[k] = s[k] * win[k];
            im[k] = 0.0f;
        }
        fft(re, im);
        float *row = &spec[(size_t)fr * bins];
        for(int b = 0; b < bins; b++)
        {
            const float m = std::sqrt(re[bin0 + b] * re[bin0 + b] + im[bin0 + b] * im[bin0 + b]);
            binSum[b] += m;
            binSq[b] += (double)m * m;
            row[b] = std::log1p(m);
        }
    }
    {
        // the tone shown: the bin that is keyed - the largest spread of its level over the window
        // (std / mean); the strongest bin was often a steady tone or the noise at the band edge.
        // Noise alone gives about 0.5 (Rayleigh), a keyed signal more; averaged over the runs
        // (about 1 s) - below 0.65 none.
        if((int)spread.size() != bins)
            spread.assign(bins, 0.5);
        int best = -1;
        double bestR = 0.65;
        for(int b = 0; b < bins; b++)
        {
            const double mean = binSum[b] / frames;
            const double var = binSq[b] / frames - mean * mean;
            const double r0 = (mean > 1e-12 && var > 0.0) ? std::sqrt(var) / mean : 0.0;
            spread[b] += 0.25 * (r0 - spread[b]);
            const double r = spread[b];
            if(r > bestR)
            {
                bestR = r;
                best = b;
            }
        }
        pitchHz = (best >= 0) ? (float)((bin0 + best) * (double)rate / fftLen) : 0.0f;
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
    // best path; the time of a character: its first frame (frames centred at fr * hop)
    const long long winStart = total - W;             // the sample of a[0]
    const long long finalEnd = total - (long long)(FINAL_S * rate);
    std::string fin, pv;
    const long long tol = (long long)(SAME_S * rate);
    if(lp && nd == 3 && T > 0 && C == (int)chars.size() + 1)
    {
        int prev = -1;
        bool pvSpace = false;           // a space after the last provisional character
        bool newer = false;             // any character after the last one out
        for(int t = 0; t < T; t++)
        {
            const float *row = lp + (size_t)t * C;
            int k = (int)(std::max_element(row, row + C) - row);
            if(k == blank)
            {
                prev = -1;
                continue;
            }
            if(k != prev)
            {
                const long long ts = winStart + (long long)t * hop * frames / T;
#ifdef DEEPCW_DEBUG
                fprintf(stderr, "%s@%.2f ", chars[k] == " " ? "_" : chars[k].c_str(), ts / (double)rate);
#endif
                // a word space: the model puts it right after the last letter of the word, but
                // only when the next word has begun - after a pause of a second or more its time is
                // long final, and when the next letter becomes final the space may be out of the
                // window already. So a space after the last character out is remembered
                // (spacePending) and put before the next character out.
                if(ts > lastCharTs + tol)
                    newer = true;
                if(chars[k] == " ")
                {
                    if(lastCharTs >= 0 && ts > lastCharTs && ts < finalEnd)
                        spacePending = true;
                    if(!pv.empty())
                        pvSpace = true;
                    prev = k;
                    continue;
                }
                // its time moves a little from run to run: near the boundary of the last run the
                // characters already out are recognised (the same one within 0.15 s)
                bool seen = false;
                for(const auto &c : recent)
                    if(c.first == k && std::llabs(c.second - ts) <= tol)
                    {
                        seen = true;
                        break;
                    }
                if(!seen && ts >= committedUntil - tol)
                {
                    if(ts < finalEnd)
                    {
                        if(spacePending)
                            fin += ' ';
                        spacePending = false;
                        fin += chars[k];
                        recent.push_back(std::make_pair(k, ts));
                        lastCharTs = ts;
                    }
                    else if(ts >= committedUntil)
                    {
                        // provisional: the space pending before the first one, the model's after
                        if(pv.empty() ? spacePending : pvSpace)
                            pv += ' ';
                        pvSpace = false;
                        pv += chars[k];
                    }
                }
            }
            prev = k;
        }
        // a pause longer than the window: the model sees no next word with the last one and puts
        // no space - nothing after the last character for 2 s (its time is near its end): a space
        if(!newer && lastCharTs >= 0 && total - lastCharTs > (long long)(2.0 * rate))
            spacePending = true;
        // a space in the provisional part after the last final character (the next word not
        // begun yet): shown
        if(pv.empty() && spacePending)
            pv = " ";
    }
#ifdef DEEPCW_DEBUG
    fprintf(stderr, " | end %.2f final<%.2f\n", total / (double)rate, finalEnd / (double)rate);
#endif
    api->ReleaseValue(res);
    api->ReleaseValue(in);
    if(finalEnd > committedUntil)
        committedUntil = finalEnd;
    while(!recent.empty() && recent.front().second < committedUntil - 2 * (long long)(SAME_S * rate))
        recent.erase(recent.begin());
    prov = pv;
    lastRunMs = (float)std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return fin;
}
