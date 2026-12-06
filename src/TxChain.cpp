// Transmitter DSP: one WDSP TXA channel, see TxChain.h
#include "TxChain.h"
#include <cstring>
#include <cmath>
#include <algorithm>

TxChain::TxChain(const TxWdsp *w)
    : wd(w), open(false), fifoInN(0), fifoOutN(0), errors(0)
{
    if(!wd)
        return;
    inBlk.assign(2 * IN_SIZE, 0.0);
    outBlk.assign(2 * IN_SIZE, 0.0);
    fifoIn.assign(IN_SIZE + MAX_BLOCK, 0.0f);
    fifoOutI.assign(IN_SIZE + MAX_BLOCK, 0.0f);
    fifoOutQ.assign(IN_SIZE + MAX_BLOCK, 0.0f);
    // one block of silence ahead: process() can always give out n samples
    fifoOutN = IN_SIZE;

    // in 48 kHz, DSP 96 kHz (as Thetis), out 48 kHz (TX0); type 1 = TX; running; slews at the
    // start only (the channel stays on); bfo = 1: the output of every exchange is waited for
    wd->OpenChannel(CHANNEL, IN_SIZE, DSP_SIZE, 48000, 96000, 48000, 1, 1, 0.010, 0.025, 0.0, 0.010, 1);
    open = true;
    wd->SetTXAPanelSelect(CHANNEL, 2);          // the microphone in I
    wd->SetTXAPanelGain1(CHANNEL, 1.0);         // the microphone gain is applied before
    wd->SetTXAFMDeviation(CHANNEL, 5000.0);     // NFM
    wd->SetTXAAMSQMutedGain(CHANNEL, -60.0);    // Gate: closed = -60 dB
    wd->SetTXAALCMaxGain(CHANNEL, 0.0);         // ALC only reduces
    wd->SetTXACFCOMPPeqRun(CHANNEL, 0);
    {
        // CPDR (CFC): the compression grows to the speech band middle, as Thetis' default
        double F[5] = { 200.0, 1000.0, 2000.0, 3000.0, 4000.0 };
        double G[5] = { 0.0, 5.0, 10.0, 10.0, 5.0 };
        double E[5] = { 0.0, 0.0, 0.0, 0.0, 0.0 };
        wd->SetTXACFCOMPprofile(CHANNEL, 5, F, G, E);
    }
    setEq(false, 0, 0, 0, 0);
}

TxChain::~TxChain()
{
    if(open)
        wd->CloseChannel(CHANNEL);
}

void TxChain::setMode(int sdrMode)
{
    if(open)
        wd->SetTXAMode(CHANNEL, sdrMode);
}

void TxChain::setFilter(double low, double high)
{
    if(!open)
        return;
    if(low > high)
        std::swap(low, high);
    wd->SetTXABandpassFreqs(CHANNEL, low, high);
}

// The 3 bands of the RX EQ (and of the old DttSP EQ): 30 .. 400, 400 .. 1500, 1500 .. 6000 Hz,
// each flat, nothing above 6 kHz (eq_impulse rolls off outside F[1] .. F[n])
void TxChain::setEq(bool on, int preamp, int low, int mid, int high)
{
    if(!open)
        return;
    double F[7] = { 0.0, 30.0, 370.0, 430.0, 1450.0, 1550.0, 6000.0 };
    double G[7] = { (double)preamp, (double)low, (double)low, (double)mid, (double)mid, (double)high, (double)high };
    wd->SetTXAEQProfile(CHANNEL, 6, F, G);
    wd->SetTXAEQRun(CHANNEL, on ? 1 : 0);
}

void TxChain::setLeveler(bool on, double topDb, int attackMs, int decayMs, int hangMs)
{
    if(!open)
        return;
    wd->SetTXALevelerTop(CHANNEL, topDb);
    wd->SetTXALevelerAttack(CHANNEL, std::max(1, attackMs));
    wd->SetTXALevelerDecay(CHANNEL, std::max(1, decayMs));
    wd->SetTXALevelerHang(CHANNEL, std::max(0, hangMs));
    wd->SetTXALevelerSt(CHANNEL, on ? 1 : 0);
}

void TxChain::setAlc(int attackMs, int decayMs, int hangMs)
{
    if(!open)
        return;
    wd->SetTXAALCAttack(CHANNEL, std::max(1, attackMs));
    wd->SetTXAALCDecay(CHANNEL, std::max(1, decayMs));
    wd->SetTXAALCHang(CHANNEL, std::max(0, hangMs));
}

void TxChain::setComp(bool on, double gainDb)
{
    if(!open)
        return;
    wd->SetTXACompressorGain(CHANNEL, gainDb);
    wd->SetTXACompressorRun(CHANNEL, on ? 1 : 0);
}

void TxChain::setCfc(bool on, double precompDb)
{
    if(!open)
        return;
    wd->SetTXACFCOMPPrecomp(CHANNEL, precompDb);
    wd->SetTXACFCOMPRun(CHANNEL, on ? 1 : 0);
}

void TxChain::setGate(bool on, double thresholdDb)
{
    if(!open)
        return;
    wd->SetTXAAMSQThreshold(CHANNEL, thresholdDb);
    wd->SetTXAAMSQRun(CHANNEL, on ? 1 : 0);
}

void TxChain::setAmCarrier(double level)
{
    if(open)
        wd->SetTXAAMCarrierLevel(CHANNEL, std::min(1.0, std::max(0.0, level)));
}

double TxChain::meterDb(int type) const
{
    return open ? wd->GetTXAMeter(CHANNEL, type) : -200.0;
}

// ---- audio thread ------------------------------------------------------------------------

// n microphone samples (mic = 0: silence) in; the IQ of whole exchanged blocks to the output
// fifo; n samples out (outI = 0: dropped)
void TxChain::exchange(const float *mic, int n, float *outI, float *outQ)
{
    if(!open || n <= 0)
    {
        if(outI)
        {
            std::memset(outI, 0, sizeof(float) * (n > 0 ? n : 0));
            std::memset(outQ, 0, sizeof(float) * (n > 0 ? n : 0));
        }
        return;
    }
    int done = 0;
    while(done < n)
    {
        // as much as fits into the input fifo
        const int take = std::min(n - done, (int)fifoIn.size() - fifoInN);
        if(mic)
            std::memcpy(&fifoIn[fifoInN], mic + done, sizeof(float) * take);
        else
            std::memset(&fifoIn[fifoInN], 0, sizeof(float) * take);
        fifoInN += take;
        done += take;
        // whole blocks through WDSP
        int used = 0;
        while(fifoInN - used >= IN_SIZE && fifoOutN + IN_SIZE <= (int)fifoOutI.size())
        {
            for(int i = 0; i < IN_SIZE; i++)
            {
                inBlk[2 * i] = fifoIn[used + i];
                inBlk[2 * i + 1] = 0.0;
            }
            int err = 0;
            wd->fexchange0(CHANNEL, &inBlk[0], &outBlk[0], &err);
            if(err)
                errors.fetch_add(1, std::memory_order_relaxed);
            for(int i = 0; i < IN_SIZE; i++)
            {
                fifoOutI[fifoOutN + i] = (float)outBlk[2 * i];
                fifoOutQ[fifoOutN + i] = (float)outBlk[2 * i + 1];
            }
            fifoOutN += IN_SIZE;
            used += IN_SIZE;
        }
        if(used > 0)
        {
            fifoInN -= used;
            std::memmove(&fifoIn[0], &fifoIn[used], sizeof(float) * fifoInN);
        }
        if(take == 0 && used == 0)
            break;                                  // cannot happen (fifo sizes); no endless loop
    }
    // n samples out
    const int give = std::min(n, fifoOutN);
    if(outI)
    {
        std::memcpy(outI, &fifoOutI[0], sizeof(float) * give);
        std::memcpy(outQ, &fifoOutQ[0], sizeof(float) * give);
        if(give < n)
        {
            std::memset(outI + give, 0, sizeof(float) * (n - give));
            std::memset(outQ + give, 0, sizeof(float) * (n - give));
        }
    }
    fifoOutN -= give;
    std::memmove(&fifoOutI[0], &fifoOutI[give], sizeof(float) * fifoOutN);
    std::memmove(&fifoOutQ[0], &fifoOutQ[give], sizeof(float) * fifoOutN);
}

void TxChain::process(const float *mic, float *outI, float *outQ, int n)
{
    exchange(mic, n, outI, outQ);
}

void TxChain::idle(int n)
{
    exchange(0, n, 0, 0);
}

// ---- PureSignal: WDSP calcc (the correction) / iqc (applied in the TXA channel) ----
void TxChain::psFeed(int n, double *tx, double *rx)
{
    if(psAvailable())
        wd->pscc(CHANNEL, n, tx, rx);
}

void TxChain::psControl(int reset, int mancal, int automode, int turnon)
{
    if(psAvailable())
        wd->SetPSControl(CHANNEL, reset, mancal, automode, turnon);
}

void TxChain::psMox(bool on)
{
    if(psAvailable())
        wd->SetPSMox(CHANNEL, on ? 1 : 0);
}

void TxChain::psInfo(int *info16)
{
    if(psAvailable())
        wd->GetPSInfo(CHANNEL, info16);
    else
        for(int i = 0; i < 16; i++)
            info16[i] = 0;
}

void TxChain::psSetHwPeak(double peak)
{
    if(psAvailable() && wd->SetPSHWPeak && peak > 0.01)
        wd->SetPSHWPeak(CHANNEL, peak);
}

double TxChain::psMaxTx()
{
    double m = 0.0;
    if(psAvailable() && wd->GetPSMaxTX)
        wd->GetPSMaxTX(CHANNEL, &m);
    return m;
}

void TxChain::psSetup()
{
    if(!psAvailable())
        return;
    // the pairs come aligned (the stamps of Micron-TRX) at 48 kHz, only while the RF is steady:
    // no delays of calcc's own
    if(wd->SetPSFeedbackRate)
        wd->SetPSFeedbackRate(CHANNEL, 48000);
    if(wd->SetPSTXDelay)
        wd->SetPSTXDelay(CHANNEL, 0.0);
    if(wd->SetPSMoxDelay)
        wd->SetPSMoxDelay(CHANNEL, 0.0);
    if(wd->SetPSLoopDelay)
        wd->SetPSLoopDelay(CHANNEL, 0.0);
}

bool TxChain::psSave(const char *file)
{
    if(!psAvailable() || !wd->PSSaveCorr)
        return false;
    wd->PSSaveCorr(CHANNEL, const_cast<char *>(file));
    return true;
}

bool TxChain::psRestore(const char *file)
{
    if(!psAvailable() || !wd->PSRestoreCorr)
        return false;
    wd->PSRestoreCorr(CHANNEL, const_cast<char *>(file));
    return true;
}

bool TxChain::psDisp(double *x, double *ym, double *yc, double *ys, double *xm, double *mcor,
                     double *xa, double *acor, int &nsamps, int &cpts)
{
    nsamps = cpts = 0;
    if(!psAvailable() || !wd->GetPSDisp)
        return false;
    double ref = 0.0;
    wd->GetPSDisp(CHANNEL, x, ym, yc, ys, xm, mcor, xa, acor, &nsamps, &cpts, &ref);
    if(nsamps > PS_DISP_MAX)
        nsamps = PS_DISP_MAX;           // (WDSP 2.10: 16 x 256 = 4096)
    return nsamps > 0;
}
