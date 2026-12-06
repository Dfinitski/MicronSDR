/*
 * DeepCwDecoder - the "DeepCW" CW decoder (CW decoder panel, type DeepCW): the neural network of
 * DeepCW (e04/deepcw-engine, AGPL-3.0-only: model.onnx + model.onnx.json next to the program),
 * run by ONNX Runtime (onnxruntime.dll of Microsoft, MIT, loaded at run time - the C API only).
 *
 * The model (model.onnx.json): the input a log1p magnitude spectrogram [1, 1, time, 65] of
 * 3200 Hz audio, FFT 256 (Hann), hop 48 (15 ms), 400 .. 1200 Hz; the output CTC log probabilities
 * [1, time, 42] (41 characters + blank), decoded by the best path.
 *
 * Streaming, about 1 s at most: every 0.25 s the last 3 s of audio are decoded. The characters
 * older than 1 s from the end of the window are final (committed once); those of the last second
 * are provisional - shown, and replaced by the next run. (Measured on synthetic CW: the model
 * gives a character as soon as its last element is in the window; 3 s windows decode as well as
 * the whole recording; a run takes about 30 ms on one core.)
 *
 * Without Qt (tested on Linux with libonnxruntime.so); the caller passes OrtGetApiBase.
 */
#ifndef DEEPCWDECODER_H
#define DEEPCWDECODER_H

#include <string>
#include <vector>

struct OrtApi;
struct OrtApiBase;
struct OrtEnv;
struct OrtSession;
struct OrtSessionOptions;
struct OrtMemoryInfo;

class DeepCwDecoder
{
public:
    typedef const OrtApiBase *(*GetApiBaseFn)(void);

    DeepCwDecoder();
    ~DeepCwDecoder();

    // modelPath: model.onnx (on Windows a UTF-16 path is made of it), metaPath: model.onnx.json
    bool init(GetApiBaseFn getApiBase, const std::string &modelPath, const std::string &metaPath,
              std::string &error);
    bool ready() const { return session != 0; }
    void reset();

    // the receiver audio, 48 kHz; returns the new final characters; provisional(): the last ones
    std::string process(const float *x, int n);
    const std::string &provisional() const { return prov; }
    float pitch() const { return pitchHz; }         // the strongest tone of the window
    float runMs() const { return lastRunMs; }

private:
    // the model
    const OrtApi *api;
    OrtEnv *env;
    OrtSessionOptions *opts;
    OrtSession *session;
    OrtMemoryInfo *mem;
    std::string inName, outName;
    std::vector<std::string> chars;
    int blank, rate, fftLen, hop, bins, bin0;
    // 48 kHz -> 3200 Hz
    std::vector<float> h, hist;
    int histPos, phase;
    // the last 3 s at 3200 Hz
    std::vector<float> ring;
    size_t ringPos;
    long long total;                    // samples at 3200 Hz so far
    long long sinceRun;
    long long committedUntil;           // samples: characters before this are out
    std::vector<std::pair<int, long long> > recent;     // the last characters out: class, time
    long long lastCharTs;               // the time of the last character out (-1: none yet)
    bool spacePending;                  // a word space after it, put out before the next one
    std::string prov;
    float pitchHz, lastRunMs;
    std::vector<double> spread;         // the keyed tone: std / mean of each bin, averaged
    std::vector<float> win, spec, re, im;
    std::string run();
    void fft(std::vector<float> &r, std::vector<float> &i) const;
    void freeAll();
};

#endif // DEEPCWDECODER_H
