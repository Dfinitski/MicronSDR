/*
 * QRxChain - receiver DSP in the manner of QUISK (Jim Ahlstrom, N2ADR), for MicronSDR.
 *
 *   48 kHz IQ -> halfband / FIR decimation (QUISK's HB45 and 48dec24 filters) to the lowest rate
 *   the filter fits (6, 12, 24 or 48 kHz) -> complex band-pass filter: equiripple
 *   (Parks-McClellan), 0.2 dB ripple, 100 dB stopband, shape factor 1.2 (QUISK's filters),
 *   designed at run time for any edges -> demodulation (SSB / CW / DIG: real part; AM: envelope;
 *   FM: phase difference) -> interpolation back to 48 kHz (QUISK's 24p4 and HB45 filters) ->
 *   QUISK's look-ahead AGC -> volume / pan.
 *
 * A new filter (width, edges, mode) is designed in a background thread and is cross-faded in
 * (20 ms, raised cosine) while the old one still runs, so the width can be changed on the fly
 * without clicks. The decimated signal is kept in rings that are fed all the time, so a new
 * filter starts with its delay line already full.
 *
 * Threads: the set... functions are called from the GUI thread, process() and the meters from
 * the audio thread; they share only atomics and the hand-over pointer of the designer.
 *
 * The filter tables of QUISK (filters.h) are used under the GPL (QUISK: GPL v2 or later).
 *
 * This file is part of MicronSDR, a modified version of ExpertSDR (GPL v3 or later).
 */
#ifndef QRXCHAIN_H
#define QRXCHAIN_H

#include <vector>
#include <complex>
#include <atomic>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <cstdint>
#include <map>
#include <chrono>

#include "NrSettings.h"

class DfnrFilter;

// WDSP functions used by the receiver (libwdsp.dll of MicronSDR: WDSP 2.10 + esdr_glue.c),
// resolved by the program; QRxChain itself does not load libraries
struct QRxWdsp {
    // noise blankers of WDSP on the IQ (EXT interface), called sample by sample
    void (*create_anbEXT)(int id, int run, int buffsize, double rate, double tau, double hangtime,
                          double advtime, double backtau, double threshold);
    void (*destroy_anbEXT)(int id);
    void (*xanbEXT)(int id, double *in, double *out);
    void (*SetEXTANBThreshold)(int id, double thresh);
    void (*create_nobEXT)(int id, int run, int mode, int buffsize, double rate, double slewtime,
                          double hangtime, double advtime, double backtau, double threshold);
    void (*destroy_nobEXT)(int id);
    void (*xnobEXT)(int id, double *in, double *out);
    void (*SetEXTNOBThreshold)(int id, double thresh);
    // audio modules (esdr_glue.c): EQ, ANF, ANR, EMNR (NR2), NNR (neural NR)
    void *(*audioCreate)(int size, int rate);
    void (*audioDestroy)(void *a);
    void (*audioProcess)(void *a, double *io);
    void (*audioSetANF)(void *a, int run, int taps, int delay, double two_mu, double gamma);
    void (*audioSetEMNR)(void *a, int run, int gainMethod, int npeMethod, int aeRun);
    void (*audioSetNNR)(void *a, int run, int model, double floorDb);
    // v385 (may be 0 with an older libwdsp.dll): the NNR tuning, the EMNR noise fill (post2)
    void (*audioSetNNRTuning)(void *a, double alpha, double kneeDb, double tau, double gmaxDb,
                              double attMs, double relMs);
    void (*audioSetEMNRPost2)(void *a, int run, double factor, double nlevel, double taperHz,
                              double rateS);
    // v386 (may be 0): the NR2 mask of AetherSDR (q, ceiling, floor, smoothing time constant)
    void (*audioSetEMNRMask)(void *a, double q, double gmax, double maskFloor, double smoothTauS);
    void (*audioSetEQ)(void *a, int run, int preamp, int low, int mid, int high);
    int  (*audioDelay)(void *a);
    int  (*wisdomLoad)(const char *file);
    int  (*wisdomSave)(const char *file);
    char wisdomFile[1024];          // FFTW wisdom (the NNR plans are slow only the first time)
};

class QRxChain
{
public:
    enum Demod { DemodSSB = 0, DemodAM = 1, DemodFM = 2, DemodSAM = 3 };
    // the NR button (v385, after AetherSDR): NNR (WDSP), DFNNR (DeepFilterNet3), NR2 (WDSP EMNR)
    enum NrType { NrNnr = NrParams::Nnr, NrDfnr = NrParams::Dfnr, NrEmnr = NrParams::Nr2 };
    enum AgcMode { AgcOff = 0, AgcLong = 1, AgcSlow = 2, AgcMed = 3, AgcFast = 4 };

    QRxChain();
    ~QRxChain();

    // ---- GUI thread ----
    void setDemod(int demod);                   // Demod
    void setFilter(double lowHz, double highHz); // pass band at the IQ baseband (LSB: negative)
    void setAgcMode(int mode);                  // AgcMode (DttSP's AGCMODE values)
    void setAgcTopDb(double db);                // AGC on: the maximum gain, dB
    void setFixedGainDb(double db);             // AGC off: the gain, dB
    void setAgcLookAheadMs(double ms);          // AGC delay (look-ahead), 2 .. 50 ms (QUISK: 15)
    void setOutputGain(double g);               // volume, linear
    void setPan(double pos);                    // 0 .. 1, 0.5 = centre (the DttSP pan law)
    void setOsc(double hz);                     // frequency shift of the input (0 for Micron)
    // S-meter: one reading per METER_BLOCK samples at 48 kHz (21.3 ms); the reading is the mean
    // power x METER_BLOCK (the DttSP sum over its 1024 buffer: the calibration scale)
    static const int METER_BLOCK = 1024;
    void setBinaural(bool on);                  // SSB / CW / DIG: L = I, R = Q of the filtered signal
    void setSquelch(bool on, double thresholdDb);   // mute below the level (S-meter scale, as DttSP)

    // ---- WDSP (GUI thread) ----
    // api: the functions (must stay valid); 0 = none. Starts the post-processing thread, which
    // makes the WDSP modules (the first time the FFTW plans take a few seconds).
    void setWdsp(const QRxWdsp *api);
    bool wdspReady() const { return postReady.load(); }
    void setNb(bool on, double threshold);      // NB  = WDSP anb (threshold as Thetis: x average)
    void setNb2(bool on, double threshold);     // NB2 = WDSP nob
    void setAnf(bool on, int taps, int delay, double twoMu, double gamma);
    // type: NrType; p: the settings of all three (only those of the type are used). A change of
    // the settings alone (the type on) goes in at once, without the cross-fade.
    void setNr(bool on, int type, const NrParams &p);
    void setEq(bool on, int preamp, int low, int mid, int high);   // dB: 400 Hz, 1.5 kHz, 6 kHz
    double postDelayMs() const { return mPostMs.load(std::memory_order_relaxed); }
    unsigned postUnderruns() const { return mPostUnder.load(std::memory_order_relaxed); }

    // ---- audio thread ----
    // inI / inQ: 48 kHz IQ, 1.0 = full scale; outL / outR: audio
    void process(const float *inI, const float *inQ, float *outL, float *outR, int n);
    // The remote mode (micron-server): the demodulated audio of the server's receiver (48 kHz,
    // after its filter and AGC) through the audio stage of this chain only: NR / ANF / EQ (WDSP,
    // as set here), the volume and the pan
    void processAudio(const float *in, float *outL, float *outR, int n);

    // ---- meters (any thread) ----
    // SIGNAL_STRENGTH as in DttSP: 10 log10 (sum of |filtered IQ|^2 over one DSP block)
    float signalStrength() const     { return mSig.load(std::memory_order_relaxed); }
    float avgSignalStrength() const  { return mSigAvg.load(std::memory_order_relaxed); }
    float adcRealDb() const          { return mAdcI.load(std::memory_order_relaxed); }
    float adcImagDb() const          { return mAdcQ.load(std::memory_order_relaxed); }
    double delayMs() const           { return mDelayMs.load(std::memory_order_relaxed) + mPostMs.load(std::memory_order_relaxed); }
    int filterTaps() const           { return mTaps.load(std::memory_order_relaxed); }
    int filterRate() const           { return mRate.load(std::memory_order_relaxed); }
    double agcGainDb() const         { return mAgcGainDb.load(std::memory_order_relaxed); }
    // Noise at the AGC input (SSB, before NR): the 20th percentile of the mean square of the
    // real part of the filter output over the last NF_BLOCKS meter blocks (dB, 1.0 = full scale;
    // -200 when nothing yet). Signals between the noise do not move it. With the AGC gain: noise
    // at the output against the AGC level (agcMaxOutDb).
    double agcInNoiseDb() const;
    static double agcMaxOutDb();      // 20 log10 (maximum output 0.7)
    double filterLowHz() const       { return sLow.load(std::memory_order_relaxed); }
    double filterHighHz() const      { return sHigh.load(std::memory_order_relaxed); }
    int demodMode() const            { return sDemod.load(std::memory_order_relaxed); }

    // Equiripple low-pass design (Parks-McClellan), odd length N, frequencies / sample rate.
    // Passband weight 1, stopband weight wStop. dev: the passband deviation reached.
    static bool remezLowpass(int N, double fPass, double fStop, double wStop,
                             std::vector<double> &h, double &dev);

    typedef std::complex<double> cpx;

private:
    QRxChain(const QRxChain &);
    QRxChain &operator=(const QRxChain &);

    // complex ring with a mirrored copy: any N recent samples are contiguous
    struct CRing {
        std::vector<cpx> b;
        int size;
        uint64_t count;
        void init(int n) { size = n; b.assign(2 * n, cpx(0, 0)); count = 0; }
        void push(const cpx &x) { int p = (int)(count % (uint64_t)size); b[p] = x; b[p + size] = x; count++; }
        // the N samples that end with sample idx, oldest first
        const cpx *endAt(uint64_t idx, int N) const { int p = (int)(idx % (uint64_t)size); return &b[p + size - N + 1]; }
    };
    // complex decimation by 2 with a real FIR
    struct CDecim2 {
        std::vector<int> idx;        // non-zero taps: index into the history (oldest first)
        std::vector<double> val;
        std::vector<cpx> hist;
        int L, pos;
        bool odd;
        void init(const double *h, int n);
        void reset();
        bool push(const cpx &x, cpx &y);
    };
    // real interpolation by 2 with a real FIR (gain 2)
    struct DInterp2 {
        std::vector<double> p0, p1;  // the two phases, reversed (oldest first)
        std::vector<double> hist;
        int L, pos;
        void init(const double *h, int n);
        void reset();
        void push(double x, double &y0, double &y1);
    };
    struct Biquad {
        double b0, b1, b2, a1, a2, z1, z2;
        void set(double B0, double B1, double B2, double A1, double A2) { b0 = B0; b1 = B1; b2 = B2; a1 = A1; a2 = A2; z1 = z2 = 0; }
        double run(double x) { double y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
    };
    // one complete filter + demodulator + interpolator, at one rate
    struct Path {
        int rateIdx;                 // 0: 48k, 1: 24k, 2: 12k, 3: 6k
        int D;                       // 48000 / rate
        int demod;
        double rate, low, high;
        int N;                       // taps
        std::vector<cpx> taps;       // complex band-pass taps, reversed (oldest sample first)
        uint64_t next;               // next ring sample to filter
        int lag;                     // extra delay, ring samples (keeps the delay of the old filter)
        // demodulators
        cpx fmPrev;
        double amDc, amAlpha;
        double deA0, deA1, deB1, deX1, deY1;
        Biquad fmLp1, fmLp2, fmHp1, fmHp2;
        // SAM (WDSP amd.c, both sidebands): PLL and the level fade
        double samPhs, samOmega, samFil, samOmin, samOmax, samG1, samG2;
        double samDc, samDcIns, samMtauR, samMtauI;
        bool bin;                    // binaural: a second (Q) channel
        std::vector<DInterp2> interp, interpQ;
        // 48 kHz output FIFOs (I, and Q when binaural)
        float fifo[1024], fifoQ[1024];
        int fr, fw, fl;
        double delay48;              // delay of this path, samples at 48 kHz (without the AGC)
        void put(float v, float q) { fifo[fw] = v; fifoQ[fw] = q; fw = (fw + 1) & 1023; fl++; }
        bool get(float &v, float &q) {
            if(fl <= 0) { v = q = 0.0f; return false; }
            v = fifo[fr]; q = fifoQ[fr]; fr = (fr + 1) & 1023; fl--; return true;
        }
    };
    struct Request {
        int demod;
        double low, high;
        bool bin;
        uint64_t serial;
    };
    // configuration of the WDSP audio modules (GUI -> post thread)
    struct PostCfg {
        bool anf; int anfTaps, anfDelay; double anfMu, anfGamma;
        bool nr; int nrType; NrParams nrp;
        bool eq; int eqPre, eqLow, eqMid, eqHigh;
        bool any() const { return anf || nr || eq; }
    };

    // designer thread
    void designerLoop();
    Path *buildPath(const Request &r, int preferRate);
    bool designPrototype(double rate, double bw, std::vector<double> &h);
    void cleanRetired();

    // audio thread
    void processChunk(const float *inI, const float *inQ, float *outL, float *outR, int n);
    void runPath(Path *p, bool meter);
    void agcInit(int bufSize);
    void agcSample(double &x, double &q, bool cpx);
    void postLoop();
    double postSample(double v);

    // rings: 48, 24, 12, 6 kHz
    CRing ring[4];
    CDecim2 decA;   // 48 -> 24  HB45
    CDecim2 decB;   // 24 -> 12  48dec24 (pass band to 5 kHz)
    CDecim2 decC;   // 24 -> 12  HB45 (to the 6 kHz ring)
    CDecim2 decD;   // 12 -> 6   48dec24
    double oscPhase;

    Path *pathA;                     // playing
    Path *pathB;                     // fading in
    int fadePos, fadeLen;
    std::atomic<Path *> pending;     // designed, not yet taken by the audio thread
    static const int RETIRE_SLOTS = 16;
    std::atomic<Path *> retired[RETIRE_SLOTS];

    std::thread designer;
    std::mutex reqMutex;
    std::condition_variable reqCv;
    Request req;
    bool reqNew, quit;
    std::map<long long, std::vector<double> > protoCache;   // (rate, bw) -> prototype
    double lastDelay48;              // delay of the last designed path (designer thread)
    int lastRateIdx;
    std::chrono::steady_clock::time_point lastReqTime;
    std::vector<long long> protoOrder;

    // settings (GUI -> audio)
    std::atomic<int> sDemod;
    std::atomic<double> sLow, sHigh;
    std::atomic<int> sAgcMode;
    std::atomic<double> sTopDb, sFixedDb, sLookMs, sVol, sPan, sOsc;

    // AGC (QUISK process_agc), 48 kHz, real audio (complex when binaural)
    std::vector<double> agcBuf, agcBufQ;
    int agcSize, agcRead, agcStart;
    bool agcClipping;
    double agcMax, agcGain, agcDelta, agcTarget;
    double agcLookUsed;
    double agcTr, agcRelease;        // release coefficient, AGC (or fixed) gain

    // meters
    double mtSum;
    int mtCnt, mtIn;
    float mtPeakI, mtPeakQ;
    double sigAvg;
    std::atomic<float> mSig, mSigAvg, mAdcI, mAdcQ;
    std::atomic<double> mDelayMs, mAgcGainDb;
    std::atomic<int> mTaps, mRate;
    // noise at the AGC input (agcInNoiseDb)
    enum { NF_BLOCKS = 128 };
    double agcInSum;
    int agcInCnt, nfIdx;
    std::atomic<float> nfRing[NF_BLOCKS];
    std::atomic<int> nfCount;

    // binaural / squelch
    std::atomic<bool> sBin, sSqlOn;
    std::atomic<double> sSqlDb;
    double sqlGain, sqlTarget;

    // ---- WDSP ----
    const QRxWdsp *wd;
    int wdId;                        // EXT id of the blankers of this receiver
    std::atomic<bool> sNb, sNb2;
    // post-processing (audio modules) in its own thread: the neural NR computes a frame now and
    // then (a few ms at once), so it must not run in the audio callback
    enum { POST_B = 256, POST_RING = 1 << 15 };
    std::thread postThread;
    std::mutex postMx;
    std::condition_variable postCv;
    bool postQuit;
    void *postObj;
    std::atomic<bool> postReady;
    std::vector<double> pin, pout;
    std::atomic<uint64_t> pinW, poutW;
    std::mutex cfgMx;
    PostCfg cfg;                     // wanted (GUI)
    std::atomic<unsigned> eqSoftSerial; // EQ gains changed while the EQ stays on: applied in place
    std::atomic<unsigned> nrSoftSerial; // NR settings changed while the NR stays on: in place
    DfnrFilter *dfnr;                // DFNNR: made by the post thread when it is first needed
    void applyNr(const PostCfg &c);  // post thread: the NR settings into WDSP / DFNNR
    std::atomic<unsigned> cfgSerial;
    std::atomic<unsigned> reqSerial; // audio thread -> post thread: apply this configuration
    std::atomic<unsigned> doneSerial;// post thread: applied
    std::atomic<bool> doneAny;       // the applied configuration has something on
    std::atomic<int> doneDelay;      // its algorithmic delay, samples
    unsigned appliedSerial;          // audio thread
    double postG;                    // processed share of the output (cross-fade)
    int postLat;                     // ring latency, samples
    uint64_t postSettle;             // the processed output is valid from this input sample
    std::atomic<double> mPostMs;
    std::atomic<unsigned> mPostUnder;
};

#endif // QRXCHAIN_H
