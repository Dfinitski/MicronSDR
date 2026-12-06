/*
 * This file is part of MicronSDR, a modified version of ExpertSDR
 *
 * MicronSDR is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3, or (at your option)
 * any later version.
 *
 * Transmitter DSP: one WDSP TXA channel (WDSP 2.10, the transmitter of Thetis / deskHPSDR).
 *
 *   microphone (48 kHz, mono) -> [fifo, blocks of IN_SIZE] -> WDSP channel (dsp 96 kHz):
 *     panel (gain) -> AM squelch (Gate) -> EQ (3 flat bands as the RX EQ) -> leveler
 *     -> CFC (CPDR) -> bandpass -> compressor (COMP) + bandpass -> ALC -> modulator
 *   -> IQ 48 kHz -> [fifo] -> the device (TX0)
 *
 * The channel runs all the time: while receiving it gets silence (idle()), so the leveler,
 * the ALC and the buffers are quiet when the transmission starts.
 *
 * Buffers: TXA's mid buffer is 2 x dsp_size; the FIR cores (EQ, bandpass) write 2 x size into
 * their output - it fits (checked with AddressSanitizer, see TxChain_test). Our own fifos are
 * fixed (IN_SIZE + the largest audio block).
 *
 * Threads: the settings from the GUI thread (WDSP locks its channel), process() / idle() from
 * the audio thread only.
 */

#ifndef TXCHAIN_H
#define TXCHAIN_H

#include <vector>
#include <atomic>

// WDSP functions of the TXA channel (resolved by DspUnit from libwdsp(_avx2).dll)
struct TxWdsp
{
    void   (*OpenChannel)(int channel, int in_size, int dsp_size, int input_samplerate, int dsp_rate,
                          int output_samplerate, int type, int state, double tdelayup, double tslewup,
                          double tdelaydown, double tslewdown, int bfo);
    void   (*CloseChannel)(int channel);
    void   (*fexchange0)(int channel, double *in, double *out, int *error);
    int    (*SetChannelState)(int channel, int state, int dmode);
    void   (*SetTXAMode)(int channel, int mode);
    void   (*SetTXABandpassFreqs)(int channel, double f_low, double f_high);
    void   (*SetTXAPanelGain1)(int channel, double gain);
    void   (*SetTXAPanelSelect)(int channel, int select);
    void   (*SetTXAEQRun)(int channel, int run);
    void   (*SetTXAEQProfile)(int channel, int nfreqs, double *F, double *G);
    void   (*SetTXALevelerSt)(int channel, int state);
    void   (*SetTXALevelerAttack)(int channel, int attack);
    void   (*SetTXALevelerDecay)(int channel, int decay);
    void   (*SetTXALevelerHang)(int channel, int hang);
    void   (*SetTXALevelerTop)(int channel, double maxgain);
    void   (*SetTXAALCAttack)(int channel, int attack);
    void   (*SetTXAALCDecay)(int channel, int decay);
    void   (*SetTXAALCHang)(int channel, int hang);
    void   (*SetTXAALCMaxGain)(int channel, double maxgain);
    void   (*SetTXACompressorRun)(int channel, int run);
    void   (*SetTXACompressorGain)(int channel, double gain);
    void   (*SetTXACFCOMPRun)(int channel, int run);
    void   (*SetTXACFCOMPprofile)(int channel, int nfreqs, double *F, double *G, double *E);
    void   (*SetTXACFCOMPPrecomp)(int channel, double precomp);
    void   (*SetTXACFCOMPPeqRun)(int channel, int run);
    void   (*SetTXAAMSQRun)(int channel, int run);
    void   (*SetTXAAMSQThreshold)(int channel, double threshold);
    void   (*SetTXAAMSQMutedGain)(int channel, double dBlevel);
    void   (*SetTXAAMCarrierLevel)(int channel, double c_level);
    void   (*SetTXAFMDeviation)(int channel, double deviation);
    double (*GetTXAMeter)(int channel, int mt);
    // PureSignal (WDSP calcc / iqc of the TXA channel); optional - 0 when the library has none
    void   (*pscc)(int channel, int size, double *tx, double *rx);
    void   (*SetPSControl)(int channel, int reset, int mancal, int automode, int turnon);
    void   (*SetPSMox)(int channel, int mox);
    void   (*GetPSInfo)(int channel, int *info);
    void   (*SetPSHWPeak)(int channel, double peak);
    void   (*GetPSMaxTX)(int channel, double *maxtx);
    void   (*SetPSMoxDelay)(int channel, double delay);
    void   (*SetPSLoopDelay)(int channel, double delay);
    double (*SetPSTXDelay)(int channel, double delay);
    void   (*SetPSFeedbackRate)(int channel, int rate);
    void   (*PSSaveCorr)(int channel, char *filename);
    void   (*PSRestoreCorr)(int channel, char *filename);
    void   (*GetPSDisp)(int channel, double *x, double *ym, double *yc, double *ys,
                        double *xm_cor, double *ym_cor, double *xa_cor, double *ya_cor,
                        int *nsamps_out, int *cpts_out, double *phs_ref_deg_out);
};

class TxChain
{
public:
    enum { IN_SIZE = 128,            // samples per fexchange0 (48 kHz)
           DSP_SIZE = 2048,          // WDSP block at 96 kHz (21 ms)
           MAX_BLOCK = 16384,        // the largest audio block the program uses
           CHANNEL = 8 };            // WDSP channel number (the receivers use no channels)
    // meters (WDSP txaMeterType)
    enum { M_MIC_PK = 0, M_EQ_PK = 2, M_LVLR_PK = 4, M_LVLR_GAIN = 6, M_CFC_PK = 7, M_CFC_GAIN = 9,
           M_COMP_PK = 10, M_ALC_PK = 12, M_ALC_GAIN = 14, M_OUT_PK = 15 };

    explicit TxChain(const TxWdsp *w);
    ~TxChain();
    bool ok() const { return open; }

    // ---- settings (GUI thread) ----
    void setMode(int sdrMode);                              // SDRMODE = the WDSP mode numbers
    void setFilter(double low, double high);                // Hz, LSB negative
    void setEq(bool on, int preamp, int low, int mid, int high);   // dB, 400 / 1500 / 6000 Hz bands
    void setLeveler(bool on, double topDb, int attackMs, int decayMs, int hangMs);
    void setAlc(int attackMs, int decayMs, int hangMs);
    void setComp(bool on, double gainDb);                   // COMP: compressor, 0 .. 20 dB
    void setCfc(bool on, double precompDb);                 // CPDR: CFC multiband compander
    void setGate(bool on, double thresholdDb);              // Gate: AM squelch of the microphone
    void setAmCarrier(double level);                        // 0 .. 1
    double meterDb(int type) const;                         // dB (gain meters: dB of gain)

    // ---- PureSignal (any thread: WDSP locks calcc) ----
    bool psAvailable() const { return open && wd->pscc && wd->SetPSControl && wd->SetPSMox && wd->GetPSInfo; }
    void psFeed(int n, double *tx, double *rx);             // n aligned pairs (interleaved complex)
    void psControl(int reset, int mancal, int automode, int turnon);
    void psMox(bool on);
    void psInfo(int *info16);
    void psSetHwPeak(double peak);
    double psMaxTx();
    void psSetup();                                         // our defaults: no WDSP delays (aligned by us)
    bool psSave(const char *file);                          // the correction to a file (WDSP thread)
    bool psRestore(const char *file);                       // from a file: applied, fixed (no adapting)
    // the last calculation (GetPSDisp): per sample x = |rx| normalized, ym = |tx| / |rx| (both
    // normalized), yc / ys = cos / sin of the phase tx vs rx; the correction curves at cpts points
    // (magnitude factor, phase deg); returns false when there is none / no library
    enum { PS_DISP_MAX = 8192, PS_DISP_PTS = 512 };
    bool psDisp(double *x, double *ym, double *yc, double *ys, double *xm, double *mcor,
                double *xa, double *acor, int &nsamps, int &cpts);

    // ---- audio thread ----
    // mic: n samples at 48 kHz; outI / outQ: n IQ samples at 48 kHz (the WDSP complex output:
    // I = real part, Q = imaginary part, USB = positive frequencies)
    void process(const float *mic, float *outI, float *outQ, int n);
    void idle(int n);                                       // silence in, output dropped

private:
    TxChain(const TxChain &);
    TxChain &operator=(const TxChain &);
    void exchange(const float *mic, int n, float *outI, float *outQ);

    const TxWdsp *wd;
    bool open;
    std::vector<double> inBlk, outBlk;      // 2 x IN_SIZE (interleaved complex)
    std::vector<float> fifoIn;              // microphone not yet exchanged
    int fifoInN;
    std::vector<float> fifoOutI, fifoOutQ;  // modulated, not yet given out
    int fifoOutN;
    std::atomic<int> errors;
};

#endif // TXCHAIN_H
