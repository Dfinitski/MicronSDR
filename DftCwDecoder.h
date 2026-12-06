/*
 * DftCwDecoder - the "DFT" CW decoder (CW decoder panel, type DFT). It began as the
 * FftCwDecoder sources given (a single-bin DFT, a Schmitt trigger over a running noise floor,
 * adaptive speed, AFC); timed by the samples (the audio comes in blocks). Version 2, tested on
 * synthetic CW (12 .. 30 WPM, AWGN, CER):
 *   - the key: the tone mixed to 0 Hz, a moving average of 0.6 dot (a matched filter for the
 *     dot - the 64 ms DFT window smeared 30 WPM), its power every 2 ms;
 *   - the levels of the last 3 s: the noise (20th percentile), the mark (90th); the Schmitt
 *     trigger around a quarter of the mark power (the half amplitude: the edges of the average
 *     cross there, the elements keep their length), not below the geometric middle of the noise
 *     and the mark, +-1.5 dB;
 *   - the trigger level (TRG, dB above the noise): no key below it - the squelch of DFT itself;
 *   - a change of the key only when it lasts a quarter of a dot (no spikes, no drop-outs);
 *   - the speed: the last 24 marks split in dots and dashes (2-means from the 20th / 80th
 *     percentile); a letter after a gap of 2 dots, a word after 5;
 *   - the frequency: the DFT bins (Hann, 256 points at 4 kHz, every 16 ms) - AFC by the peak
 *     between the bins (parabolic, smoothed) while the key is down, and a capture of a signal
 *     up to 200 Hz from the tone given (every 0.5 s).
 */
#ifndef DFTCWDECODER_H
#define DFTCWDECODER_H

#include <string>
#include <vector>
#include <deque>

class DftCwDecoder
{
public:
    DftCwDecoder(double sampleRate = 4000.0, int dftSize = 256);

    void setPitch(double hz);           // the tone to start from (the AFC moves it if on)
    void setAfc(bool on) { afc = on; }
    void setTrigger(double db) { trigDb = db; }     // the key-down threshold above the noise, dB
    void reset();
    std::string process(const float *x, int n);     // 4 kHz audio -> new characters

    double pitch() const { return afc ? fineHz : pitchSet; }
    double wpm() const { return 1200.0 / dotMs; }
    bool keyDown() const { return down; }

private:
    double fs;
    int N, step;
    int bin;
    int startBin;                       // the tone given (AFC capture: +-200 Hz around it)
    std::vector<double> capAcc;         // AFC capture: the mean level of each bin, 0.5 s
    int capN;
    double pitchSet;
    bool afc;
    std::vector<float> win, buf;
    size_t bufRd;
    bool down;
    long long samplesInState;           // samples since the last key change
    std::string symbol;                 // dots and dashes of the character so far
    bool charDone, wordDone;            // this gap: the character / the word space already out
    float floorMag;
    double dotMs, smooth;
    int afcHold;
    float peakMag;                      // the mark level
    std::deque<double> marks;           // the last marks, ms
    std::vector<float> hist;            // the centre bin, the last 96 steps (1.5 s)
    int histPos, histN;
    // the keying (v2): the tone mixed to 0 Hz, a moving average of 0.6 dot (a matched filter
    // for the dot), its power every 2 ms; the noise floor and the mark level from the last 3 s
    double trigDb;
    double fineHz;                      // the tone, between the bins (AFC: parabolic, smoothed)
    double mixPh;
    std::vector<float> mr, mi;          // the mixed samples of the moving average
    int mPos, mLen;
    double sr, si;
    int tickCnt;
    std::vector<float> ehist;           // the power, 2 ms steps, the last 3 s
    int ePos, eN, eUpd;
    float floorP, markP;
    int pend;                           // ticks the other state has lasted (not yet taken)
    long long ticksInState;
    void tick(float p, std::string &out);
    float binMag(int k) const;
    void frame(std::string &out);
    void keyChange(bool nowDown, double ms, std::string &out);
    void gapCheck(std::string &out);
    bool adaptDot(double ms);
    static std::string lookup(const std::string &s);
};

#endif // DFTCWDECODER_H
