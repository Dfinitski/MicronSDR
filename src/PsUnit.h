/*
 * This file is part of MicronSDR, a modified version of ExpertSDR (GPL v3 or later).
 *
 * PsUnit - PureSignal (adaptive predistortion of the PA) for Micron-TRX, button PS of the bottom
 * bar. The correction itself is WDSP's calcc / iqc of the TXA channel (TxChain, GPL as the rest
 * of the program); this unit makes its input: pairs (the sample sent, its feedback) aligned in
 * time, from the stamps of Micron-TRX (MicronTrx::psOnRx0, FPGA MNP-1.2 + PS):
 *
 *   RX0 sample j of a stamped packet is the feedback of the sent sample
 *       tau_j = N(SN, k) + 8 * phase / 1600 + j - D
 *   D = 30.08 TX samples (the digital chain, simulated) + the hardware (DAC, LPF, PA, ADC),
 *   searched once in 30.0 .. 30.2 (finer than the 32-tap sinc interpolation needs), saved.
 *
 *   - while transmitting (not CW) with PS on: MicronTrx tunes RX0 to the TX frequency, sets the
 *     PS attenuator (automatic: the feedback peak at -20 .. -10 dBFS) and gives the usable
 *     packets (steady RF: PTT + UCP 58 + 6 ms; continuous stamps; no CLIP) with the sent
 *     samples around them;
 *   - here: the sent signal interpolated at tau (32-tap windowed sinc), the feedback as it is or
 *     conjugated (whichever the device's RX / TX IQ conventions need: found from the data), fed
 *     to WDSP pscc (automatic mode: it collects, fits AM/AM and AM/PM, the TXA iqc applies the
 *     inverse; repeated while transmitting; the last correction stays between transmissions);
 *   - the delay search: the residual |y - G x(tau)|^2 / |y|^2 of the linear part (|x| below half
 *     of the peak) against D: coarse 20 .. 40 (in case of an offset), then 0.01 steps; it needs a
 *     signal with a changing envelope (2 TONE, speech) - a single tone cannot show a delay;
 *   - the HW peak of calcc = 1.0: the ratio of the reference to the TXA signal at full scale
 *     (iqc looks the correction up by the TXA |u|, calcc bins |x| / HW peak; here x = u, as sent).
 *     calcc needs samples in its top bins: the TX peak must be near 0 dBFS (the ALC ceiling).
 * Reset of the correction: a band change (the PA, the gain of the loop differ), the menu.
 */
#ifndef PSUNIT_H
#define PSUNIT_H

#include <QThread>
#include <QString>
#include <atomic>
#include <vector>
#include <mutex>
#include "SdrPlugin/MicronTrx/MicronTrx.h"

class SdrPlugin;
class DspUnit;
class TxChain;

class PsUnit : public QThread
{
    Q_OBJECT
public:
    PsUnit(SdrPlugin *sdr, DspUnit *tx, QObject *parent = 0);
    ~PsUnit();

    // ---- GUI thread ----
    void setEnabled(bool on);                   // the PS button
    bool enabled() const { return en.load(); }
    bool available() const;                     // the WDSP library has PureSignal
    void setTransmitting(bool tx, bool cw);     // TX start / end (cw: PS not possible)
    void resetCorrection();                     // a band change, the menu
    void searchDelay();                         // the menu: search D again at the next TX
    void setDelay(double d, bool searched, int conj);   // from the settings
    double delay() const { return dly.load(); }
    bool delaySearched() const { return dlyOk.load(); }
    int  conj() const { return cj.load(); }     // -1 not known yet, 0 as is, 1 conjugated
    void setHwPeak(double p);
    double hwPeak() const { return hwPk.load(); }
    // the way of calculating: AUTO = again and again while transmitting (adapts); SINGLE = one
    // calculation at the next transmission, then the correction is kept (fixed)
    enum Mode { MODE_AUTO, MODE_SINGLE };
    void setMode(int m);
    int  mode() const { return md.load(); }
    // the correction to / from a file (the PS window: per band). Restore: applied at once, kept
    // fixed (WDSP: "turn on"); AUTO / SINGLE / reset start calculating again.
    void saveCorrection(const QString &file);
    void restoreCorrection(const QString &file);
    // the spectrum of the feedback and of the reference: the last SPEC_N aligned pairs from
    // contiguous packets (the feedback as conjugated when needed); false: not enough yet
    enum { SPEC_N = 8192 };
    bool spectrumPairs(std::vector<float> &tx, std::vector<float> &rx, double &ageMs);
    double txPeak() const { return txPk.load(); }       // the largest |x| of this / the last TX
    // WDSP calcc info[0..15] as it is (for study)
    void wdspInfo(int *info16);
    TxChain *chain() const;

    // the state for the button / tooltip (any thread)
    enum State { ST_OFF, ST_IDLE, ST_NOFEEDBACK, ST_SEARCH, ST_COLLECT, ST_CORRECTING, ST_NOLIB, ST_CW };
    struct Status {
        int state;
        int fbLevel;            // WDSP info[4] (good: about 128 .. 181)
        bool correcting;        // the iqc correction runs
        int wdspState;          // calcc state (info[15])
        double residualDb;      // of the delay search
        float peakDb;           // the feedback peak, dBFS
        int att;                // the PS attenuator, dB
        int used, skipped, clip; // packets in the last status period
    };
    Status status();

signals:
    void delayFound(double d, int conj);        // to be saved

protected:
    void run() override;

private:
    SdrPlugin *sdr;
    DspUnit *dsp;
    std::atomic<bool> en{false}, txOn{false}, cwOn{false}, quit{false};
    std::atomic<bool> resetReq{false}, searchReq{false}, ctrlDirty{false};
    std::atomic<double> dly{30.10};
    std::atomic<bool> dlyOk{false};
    std::atomic<int> cj{-1};
    std::atomic<double> hwPk{1.0};
    std::atomic<int> md{MODE_AUTO};
    std::atomic<double> txPk{0.0};
    std::mutex fileMx;
    QString saveFile, restoreFile;      // requests for the thread
    std::mutex specMx;
    std::vector<float> specTx, specRx;  // ring, interleaved
    unsigned specWr = 0, specFill = 0;
    qint64 specPrevN = -1;
    qint64 specMs = 0;
    void specPush(qint64 n, const double *tx, const double *rx, int k);
    std::mutex stMx;
    Status st;
    // the 32-tap windowed sinc, PHASES fractional positions
    enum { TAPS = 32, PHASES = 512 };
    std::vector<float> sincTab;
    void makeSinc();
    bool interp(const float *x, double t, double &re, double &im) const;
    double residual(const std::vector<MicronTrx::PsRec> &recs, double d, int conj, double *gainOut) const;
    bool search(const std::vector<MicronTrx::PsRec> &recs, QString &why);
};

#endif // PSUNIT_H
