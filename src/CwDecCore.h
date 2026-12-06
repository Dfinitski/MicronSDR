/*
 * CwDecCore - the CW decoder without Qt: the receiver audio (48 kHz) -> text.
 *   - 48 -> 4 kHz: a low pass FIR (windowed sinc, 1.5 kHz, Blackman, 241 taps), every 12th output;
 *   - the decoder: ggmorse (Georgi Gerganov, MIT, ggmorse/): it finds the tone (pitch) in 300 ..
 *     1200 Hz and the speed (5 .. 55 WPM) by itself, or uses the pitch given;
 *   - or (type DFT) DftCwDecoder: a single-bin DFT at the tone, AFC, a Schmitt trigger;
 *   - or (type DEEP) DeepCwDecoder: the DeepCW neural network (ONNX Runtime), the 48 kHz audio
 *     itself; it puts out final and provisional characters, no squelch (it is quiet on noise);
 *   - a squelch: the contrast of the tone (its level with the key down against the key up, the
 *     90th / 25th percentile of its envelope over the last 3 s, dB); below the threshold the
 *     characters are dropped - the noise alone makes letters of E, T, I ...
 */
#ifndef CWDECCORE_H
#define CWDECCORE_H

#include <string>
#include <vector>
#include <memory>

class GGMorse;
class DftCwDecoder;
class DeepCwDecoder;

class CwDecCore
{
public:
    CwDecCore();
    ~CwDecCore();

    enum Type { GGM = 0, DFT = 1, DEEP = 2 };   // the panel: GGM, DFT, DeepCW
    // DeepCW: the model and ONNX Runtime (OrtGetApiBase of onnxruntime.dll); false: error
    bool initDeep(void *getApiBase, const std::string &model, const std::string &meta, std::string &error);
    bool deepReady() const;
    std::string provisional() const;    // DeepCW: the characters of the last second
    void setType(int t);
    void setPitch(float hz);            // <= 0: found by itself (DFT: AFC from the CW pitch)
    void setCwPitch(float hz) { cwPitch = hz; }     // DFT: the tone to start from
    void setSquelch(float db) { sqlDb = db; }   // 0: off
    void reset();

    // the audio, 48 kHz; returns the new characters (upper case, ' ' between the words)
    std::string process(const float *x, int n);

    float pitch() const { return pitchNow; }    // Hz, the tone decoded
    float wpm() const { return wpmNow; }
    float contrastDb() const { return contrast; }
    bool  open() const { return contrast >= sqlDb; }

private:
    std::unique_ptr<GGMorse> gg;
    std::unique_ptr<DftCwDecoder> dft;
    std::unique_ptr<DeepCwDecoder> deep;
    int type;
    float cwPitch, dftStart;
    float pitchSet, sqlDb, pitchNow, wpmNow, contrast;
    // decimator
    std::vector<float> h, hist;
    int histPos, phase;
    // 4 kHz samples for ggmorse
    std::vector<float> buf;
    size_t bufRd;
    // GGM, the tone given: the band pass 80 Hz before it
    float bpHz = 0.0f;
    double bpB0 = 0.0, bpA1 = 0.0, bpA2 = 0.0, bpZ[2][2] = { { 0.0, 0.0 }, { 0.0, 0.0 } };
    // tone envelope (squelch)
    double ph, zr, zi;
    int envCnt;
    double envAcc;
    std::vector<float> env;             // 10 ms values, the last 3 s
    size_t envPos;
    void makeGg();
};

#endif // CWDECCORE_H
