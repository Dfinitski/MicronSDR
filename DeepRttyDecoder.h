/*
 * DeepRttyDecoder - the RTTY decoder of the RTD panel: the neural network of DeepRTTY (e04/deeprtty,
 * AGPL-3.0-only: deeprtty.onnx + deeprtty.onnx.json next to the program), run by ONNX Runtime
 * (onnxruntime.dll, the C API, as DeepCW). 45.45 baud, 170 Hz shift (the model knows only these).
 *
 * The receiver audio (48 kHz) -> the RTTY signal centred at 800 Hz, 3200 S/s, as the model wants:
 *   - mixed down by its centre frequency (the tone between mark and space, audio Hz), a low pass
 *     700 Hz (Blackman, 481 taps), every 15th sample (3200 S/s), mixed up to 800 Hz;
 *   - mark below space as the model wants (the RF mark is the higher frequency: in LSB the lower
 *     tone). USB: the spectrum mirrored (setInvert); REV mirrors it once more;
 *   - the model (deeprtty.onnx.json): a magnitude spectrogram [1, 1, time, 13] (FFT 128, Hann 96,
 *     hop 24, 650 .. 950 Hz), normalized by the noise (the 25 % quantile of the active frames),
 *     log1p; the output CTC log probabilities [1, time / 2, 33]: the 32 ITA2 codes + blank,
 *     decoded by the best path; ITA2 -> text with the letters / figures shift kept.
 *   - streaming: every 0.5 s the last 12 s are decoded; the characters older than 1 s from the
 *     end are final (once), those of the last second provisional (shown, replaced by the next run).
 *     (Tested on synthetic RTTY in white noise against the streaming example of DeepRTTY, which
 *     merges 12 s windows every 8 s: the same character error rate, 1 s instead of 8 .. 12 s late.)
 *   - the centre is the one set (no search of its own). The level shown (as the CW decoder): the
 *     contrast of the mark and of the space (keyed against not keyed, the last 3 s), the weaker
 *     one, dB.
 *
 * Without Qt; the caller passes OrtGetApiBase.
 */
#ifndef DEEPRTTYDECODER_H
#define DEEPRTTYDECODER_H

#include <string>
#include <vector>

struct OrtApi;
struct OrtApiBase;
struct OrtEnv;
struct OrtSession;
struct OrtSessionOptions;
struct OrtMemoryInfo;

class DeepRttyDecoder
{
public:
    typedef const OrtApiBase *(*GetApiBaseFn)(void);

    DeepRttyDecoder();
    ~DeepRttyDecoder();

    bool init(GetApiBaseFn getApiBase, const std::string &modelPath, const std::string &metaPath,
              std::string &error);
    bool ready() const { return session != 0; }
    void reset();

    void setCentre(double hz);          // the RTTY centre (between mark and space), audio Hz
    void setInvert(bool on) { invert = on; }    // the spectrum mirrored (USB, REV)
    void setUsos(bool on) { usos = on; }        // unshift on space (letters after a space)

    // the receiver audio, 48 kHz; returns the new final characters ('\n' for CR / LF)
    std::string process(const float *x, int n);
    const std::string &provisional() const { return prov; }
    double centre() const { return fc; }
    float levelDb() const { return level; }     // the contrast of the tones (as CW), dB
    float runMs() const { return lastRunMs; }

private:
    // the model
    const OrtApi *api;
    OrtEnv *env;
    OrtSessionOptions *opts;
    OrtSession *session;
    OrtMemoryInfo *mem;
    std::string inName, outName;
    int blank, rate, fftLen, winLen, hop, outHop, bins, bin0;
    double qNoise, qRef, relSilent, rayleigh, minRelPeak, minNoise;
    bool invert, usos;
    double fc;
    // 48 kHz -> 3200 S/s complex at the centre
    std::vector<float> h, hr, hi;
    int histPos, phase;
    double mixPh, upPh;
    // the last 12 s at 3200 S/s (800 Hz centred)
    std::vector<float> ring;
    size_t ringPos;
    long long total, sinceRun, committedUntil;
    std::vector<std::pair<int, long long> > recent;     // the last codes out: code, time
    bool figs;                          // ITA2: figures shift (of the final text)
    std::string prov;
    float lastRunMs;
    float level;
    std::vector<float> win, spec, re, im;
    std::string run();
    std::string ita2(const std::vector<int> &codes, bool &figShift) const;
    static void fft(std::vector<float> &r, std::vector<float> &i);
    void freeAll();
};

#endif // DEEPRTTYDECODER_H
