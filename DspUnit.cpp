/*
 * This file is part of MicronSDR, a modified version of ExpertSDR
 *
 * MicronSDR is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3, or (at your option)
 * any later version.
 *
 * MicronSDR is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with GNU Radio; see the file COPYING.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street,
 * Boston, MA 02110-1301, USA.
 *
 *
 * Copyright (C) 2012 Valery Mikhaylovsky
 * The authors can be reached by email at maksimus1210@gmail.com
 */
#include "DspUnit.h"
#include "RemoteDsp.h"
#include "math.h"
#include <stdio.h>
#include <stdlib.h>
#include <QDebug>
#include <QLibrary>
#include <QDir>
#include <QFile>
#include <cstring>
#include <cmath>
#include <algorithm>

static double y2=0.0;

DspUnit::DspUnit(void *UsrData, QObject *parent, bool tx): QThread(parent)
{
	UserData = UsrData;


	use_last = false;
	tri_direction = 1;
	tri_val = 0.0;
	saw_val = 0.0;
	saw_direction = 1;

	DspSamleRate = 48000;

	qrx = 0;
	qrxOn = false;
	agcTopDb = 85.0;
	agcFixedDb = 20.0;
	outGain = 1.0;
	panPos = 0.5;
	oscHz = 0.0;
	agcLookMs = 15.0;
	nbOn = nb2On = anfOn = nrOn = binOn = sqlOn = eqOn = false;
	nbThr = nb2Thr = 3.3;
	sqlDb = -160.0;
	anfTaps = 64; anfDelay = 16; anfMu = 1e-4; anfGamma = 0.1;
	nrType = QRxChain::NrNnr;
	eqVal[0] = eqVal[1] = eqVal[2] = eqVal[3] = 0;
	rxLow = 100.0;
	rxHigh = 2800.0;
	rxAgc = agcMED;
	SdrMode = LSB;
	isLoad = true;
	isTx = tx;
	txc = 0;
	txOn = false;
	txFdv = false;
	txEqRun = false;
	txEqVal[0] = txEqVal[1] = txEqVal[2] = txEqVal[3] = 0;
	txCompOn = txCfcOn = txGateOn = txLevOn = false;
	txCompDb = 10.0; txCfcDb = 5.0; txGateDb = -60.0; txLevTop = 15.0;
	txLevAttack = 1; txLevDecay = 500; txLevHang = 500;
	txAlcAttack = 1; txAlcDecay = 10; txAlcHang = 500;
	txFiltLow = 100.0; txFiltHigh = 2800.0; txCarrier = 0.5;

	TrxMode = tx ? TX : RX;
	DspSamleRate = 48000.0;
	GlitchBufTxIn = 1;
	GlitchBufTxOut = 1;
	GlitchBufRxIn = 1;
	GlitchBufRxOut = 1;
	RitEnable = false;
	RitValue = 0;
	hwRxTuning = false;

	isRx2On = false;
	Rx1Bal = Rx2Bal = 50;
	rxLow = 100.0;
	rxHigh = 2800.0;
	rxAgc = agcMED;
	SdrMode = LSB;
}

DspUnit::~DspUnit()
{
    qrxOn = false;
    delete qrx;
    txOn = false;
    delete txc;
    txc = 0;
}

// ---- the remote mode (RemoteDsp.h) -------------------------------------------------------------

namespace RemoteDsp {
std::atomic<bool> active { false };
std::atomic<void *> owner { nullptr };
std::atomic<float> level { -200.0f };
std::atomic<float> levelAvg { -200.0f };
std::function<void(const QString &)> send;
std::atomic<int> txMode { 1 };
std::atomic<float> txCarrier { 0.5f };
}

// The receiver chain of the server is set up exactly as this one would be: the demodulation and
// the pass band at the IQ baseband (QRxChain::setFilter), the AGC (QRxChain::setAgc...)
void DspUnit::remoteSync()
{
    if(!RemoteDsp::active.load() || RemoteDsp::owner.load() != this || !RemoteDsp::send)
        return;
    RemoteDsp::send(QString("rx_filter_iq:%1,%2,%3;agc_raw:%4,%5,%6,%7;")
                        .arg(qrxDemod(SdrMode)).arg(rxLow, 0, 'f', 1).arg(rxHigh, 0, 'f', 1)
                        .arg((int)rxAgc).arg(agcTopDb, 0, 'f', 1).arg(agcFixedDb, 0, 'f', 1).arg(agcLookMs, 0, 'f', 1));
}

static const char *remoteModeName(SDRMODE m)
{
    switch(m)
    {
    case LSB:  return "lsb";
    case CWL:  return "cwl";
    case CWU:  return "cwu";
    case FMN:  return "fm";
    case AM:
    case SAM:
    case DSB:  return "am";
    case DIGU:
    case FDV:  return "digu";
    case DIGL: return "digl";
    default:   return "usb";
    }
}

void DspUnit::remoteTxSync()
{
    if(!isTx || !RemoteDsp::active.load())
        return;
    // the WDSP TXA keeps its mode and filter (the TX spectrum, the monitor as always); MicronTrx
    // takes the processed audio out of its output by the mode. The server gets the mode and the
    // audio pass band (positive edges; an AM / FM band around zero: 100 .. its edge)
    RemoteDsp::txMode = (int)SdrMode;
    RemoteDsp::txCarrier = (float)txCarrier;
    double lo = std::fabs(txFiltLow), hi = std::fabs(txFiltHigh);
    if(lo > hi)
        std::swap(lo, hi);
    if(txFiltLow < 0 && txFiltHigh > 0)
    {
        hi = std::max(std::fabs(txFiltLow), std::fabs(txFiltHigh));
        lo = 100.0;
    }
    if(RemoteDsp::send)
        RemoteDsp::send(QString("modulation:0,%1;tx_filter_band:0,%2,%3;tx_am_carrier:%4;").arg(remoteModeName(SdrMode))
                            .arg(qRound(lo)).arg(qRound(hi)).arg(txCarrier, 0, 'f', 2));
}

void DspUnit::remoteTxRestore()
{
    if(!isTx || !txc)
        return;
    txc->setMode(SdrMode == FDV ? (int)DIGU : (int)SdrMode);
    txc->setFilter(txFiltLow, txFiltHigh);
}

// ---- QUISK receiver --------------------------------------------------------------------------

int DspUnit::qrxDemod(SDRMODE m)
{
    switch(m)
    {
    case AM:
        return QRxChain::DemodAM;
    case SAM:       // synchronous AM (the PLL of WDSP amd.c)
        return QRxChain::DemodSAM;
    case FMN:
        return QRxChain::DemodFM;
    default:        // LSB, USB, CW, DIG, FDV, DRM (DSB: removed): the real part
        return QRxChain::DemodSSB;
    }
}

void DspUnit::qrxPushAll()
{
    qrx->setDemod(qrxDemod(SdrMode));
    qrx->setFilter(rxLow, rxHigh);
    qrx->setAgcMode((int)rxAgc);
    qrx->setAgcTopDb(agcTopDb);
    qrx->setFixedGainDb(agcFixedDb);
    qrx->setAgcLookAheadMs(agcLookMs);
    qrx->setOutputGain(outGain);
    qrx->setPan(panPos);
    qrx->setOsc(oscHz);
    qrx->setBinaural(binOn);
    qrx->setSquelch(sqlOn, sqlDb);
    qrx->setWdsp(wdsp());
    qrx->setNb(nbOn, nbThr);
    qrx->setNb2(nb2On, nb2Thr);
    qrx->setAnf(anfOn, anfTaps, anfDelay, anfMu, anfGamma);
    qrx->setNr(nrOn, nrType, nrPar);
    qrx->setEq(eqOn, eqVal[0], eqVal[1], eqVal[2], eqVal[3]);
}

// ---- WDSP ------------------------------------------------------------------------------------

static QRxWdsp g_wdsp;
static int g_wdspState = 0;         // 0: not tried, 1: loaded, -1: not available
static QString g_wdspInfo;
static QLibrary *g_wdspLib = 0;
static TxWdsp g_wdspTx;
static int g_wdspTxState = 0;       // 0: not tried, 1: loaded, -1: not available

const QRxWdsp *DspUnit::wdsp()
{
    if(g_wdspState != 0)
        return g_wdspState > 0 ? &g_wdsp : 0;
    g_wdspState = -1;
    // the AVX2 build (about twice faster neural NR) when the processor can do it
    bool avx2 = false;
#if defined(__GNUC__) && (defined(__x86_64__) || defined(__i386__))
    __builtin_cpu_init();
    avx2 = __builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma");
#endif
    QLibrary *lib = new QLibrary(avx2 ? "libwdsp_avx2" : "libwdsp");
    if(!lib->load() && avx2)
    {
        lib->setFileName("libwdsp");
        lib->load();
    }
    if(!lib->isLoaded())
    {
        g_wdspInfo = "WDSP not found (" + lib->errorString() + ")";
        qWarning() << "WDSP:" << g_wdspInfo;
        return 0;
    }
    bool ok = true;
    auto r = [&](const char *name) {
        QFunctionPointer f = lib->resolve(name);
        if(!f)
        {
            ok = false;
            qWarning() << "WDSP: no" << name;
        }
        return f;
    };
    g_wdspLib = lib;
    QRxWdsp &w = g_wdsp;
    w.create_anbEXT = (decltype(w.create_anbEXT))r("create_anbEXT");
    w.destroy_anbEXT = (decltype(w.destroy_anbEXT))r("destroy_anbEXT");
    w.xanbEXT = (decltype(w.xanbEXT))r("xanbEXT");
    w.SetEXTANBThreshold = (decltype(w.SetEXTANBThreshold))r("SetEXTANBThreshold");
    w.create_nobEXT = (decltype(w.create_nobEXT))r("create_nobEXT");
    w.destroy_nobEXT = (decltype(w.destroy_nobEXT))r("destroy_nobEXT");
    w.xnobEXT = (decltype(w.xnobEXT))r("xnobEXT");
    w.SetEXTNOBThreshold = (decltype(w.SetEXTNOBThreshold))r("SetEXTNOBThreshold");
    w.audioCreate = (decltype(w.audioCreate))r("esdrAudioCreate");
    w.audioDestroy = (decltype(w.audioDestroy))r("esdrAudioDestroy");
    w.audioProcess = (decltype(w.audioProcess))r("esdrAudioProcess");
    w.audioSetANF = (decltype(w.audioSetANF))r("esdrAudioSetANF");
    w.audioSetEMNR = (decltype(w.audioSetEMNR))r("esdrAudioSetEMNR");
    w.audioSetNNR = (decltype(w.audioSetNNR))r("esdrAudioSetNNR");
    // v385: optional (an older libwdsp.dll: the NNR tuning and the NR2 noise fill are not there)
    w.audioSetNNRTuning = (decltype(w.audioSetNNRTuning))lib->resolve("esdrAudioSetNNRTuning");
    w.audioSetEMNRPost2 = (decltype(w.audioSetEMNRPost2))lib->resolve("esdrAudioSetEMNRPost2");
    if(!w.audioSetNNRTuning || !w.audioSetEMNRPost2)
        qWarning() << "WDSP: an older libwdsp.dll - no NNR tuning / NR2 noise fill (v385)";
    w.audioSetEMNRMask = (decltype(w.audioSetEMNRMask))lib->resolve("esdrAudioSetEMNRMask");
    if(!w.audioSetEMNRMask)
        qWarning() << "WDSP: an older libwdsp.dll - no NR2 mask controls (v386)";
    w.audioSetEQ = (decltype(w.audioSetEQ))r("esdrAudioSetEQ");
    w.audioDelay = (decltype(w.audioDelay))r("esdrAudioDelay");
    w.wisdomLoad = (decltype(w.wisdomLoad))r("esdrWisdomLoad");
    w.wisdomSave = (decltype(w.wisdomSave))r("esdrWisdomSave");
    typedef int (*VerFn)();
    VerFn ver = (VerFn)r("esdrVersion");
    if(!ok)
    {
        g_wdspInfo = "WDSP: " + lib->fileName() + " is not the MicronSDR build";
        qWarning() << g_wdspInfo;
        return 0;
    }
    // FFTW wisdom next to Options.ini: the plans of the neural NR are made once (a few seconds)
    QByteArray wf = QDir::toNativeSeparators(QDir::homePath() + "/MicronSDR/wdspWisdom.txt").toLocal8Bit();
    std::strncpy(w.wisdomFile, wf.constData(), sizeof(w.wisdomFile) - 1);
    w.wisdomFile[sizeof(w.wisdomFile) - 1] = 0;
    g_wdspState = 1;
    g_wdspInfo = QString("WDSP %1.%2%3").arg(ver() / 100).arg(ver() % 100, 2, 10, QChar('0'))
                 .arg(lib->fileName().contains("avx2") ? " AVX2" : "");
    qDebug() << "WDSP loaded:" << lib->fileName() << g_wdspInfo;
    return &g_wdsp;
}

// The TXA channel functions of the same library (the transmitter)
const TxWdsp *DspUnit::wdspTx()
{
    if(g_wdspTxState != 0)
        return g_wdspTxState > 0 ? &g_wdspTx : 0;
    if(!wdsp() || !g_wdspLib)
    {
        g_wdspTxState = -1;
        return 0;
    }
    g_wdspTxState = -1;
    bool ok = true;
    auto r = [&](const char *name) {
        QFunctionPointer f = g_wdspLib->resolve(name);
        if(!f)
        {
            ok = false;
            qWarning() << "WDSP TX: no" << name;
        }
        return f;
    };
    TxWdsp &t = g_wdspTx;
#define TXR(fn) t.fn = (decltype(t.fn))r(#fn)
    TXR(OpenChannel); TXR(CloseChannel); TXR(fexchange0); TXR(SetChannelState);
    TXR(SetTXAMode); TXR(SetTXABandpassFreqs); TXR(SetTXAPanelGain1); TXR(SetTXAPanelSelect);
    TXR(SetTXAEQRun); TXR(SetTXAEQProfile);
    TXR(SetTXALevelerSt); TXR(SetTXALevelerAttack); TXR(SetTXALevelerDecay); TXR(SetTXALevelerHang);
    TXR(SetTXALevelerTop);
    TXR(SetTXAALCAttack); TXR(SetTXAALCDecay); TXR(SetTXAALCHang); TXR(SetTXAALCMaxGain);
    TXR(SetTXACompressorRun); TXR(SetTXACompressorGain);
    TXR(SetTXACFCOMPRun); TXR(SetTXACFCOMPprofile); TXR(SetTXACFCOMPPrecomp); TXR(SetTXACFCOMPPeqRun);
    TXR(SetTXAAMSQRun); TXR(SetTXAAMSQThreshold); TXR(SetTXAAMSQMutedGain);
    TXR(SetTXAAMCarrierLevel); TXR(SetTXAFMDeviation); TXR(GetTXAMeter);
#undef TXR
    // PureSignal: optional (an older library: no PS, the transmitter works)
#define TXO(fn) t.fn = (decltype(t.fn))g_wdspLib->resolve(#fn)
    TXO(pscc); TXO(SetPSControl); TXO(SetPSMox); TXO(GetPSInfo); TXO(SetPSHWPeak); TXO(GetPSMaxTX);
    TXO(SetPSMoxDelay); TXO(SetPSLoopDelay); TXO(SetPSTXDelay); TXO(SetPSFeedbackRate);
    TXO(PSSaveCorr); TXO(PSRestoreCorr); TXO(GetPSDisp);
#undef TXO
    if(!t.pscc)
        qWarning() << "WDSP TX: no PureSignal (pscc) in the library";
    if(!ok)
        return 0;
    g_wdspTxState = 1;
    return &g_wdspTx;
}

QString DspUnit::wdspInfo()
{
    return g_wdspInfo;
}

void DspUnit::setNrMode(int type, const NrParams &p)
{
    nrType = type;
    nrPar = p;
    if(qrx)
        qrx->setNr(nrOn, nrType, nrPar);
}

void DspUnit::setAnfWdsp(int taps, int delay, double mu, double gamma)
{
    anfTaps = taps;
    anfDelay = delay;
    anfMu = mu;
    anfGamma = gamma;
    if(qrx)
        qrx->setAnf(anfOn, anfTaps, anfDelay, anfMu, anfGamma);
}

void DspUnit::setQuiskRx(bool on)
{
    if(on && !qrx)
    {
        qrx = new QRxChain();
        qrxPushAll();
    }
    qrxOn = on && qrx;
    qDebug() << "DSP receiver:" << (qrxOn ? "QUISK + WDSP" : "off");
}

QString DspUnit::libraryFile() const
{
    return isTx ? QString("WDSP TXA") : QString("QUISK RX");
}

// Second receiver: start with the receive settings of the main one
void DspUnit::copyRxSettingsFrom(DspUnit *src)
{
    SetMode(src->SdrMode);
    SetFilter(src->rxLow, src->rxHigh, 2048, RX);
    SetRxAgc(src->rxAgc);
}

// Receivers: the QUISK receiver; the transmitter: the WDSP TXA channel with all its settings
// (no thread of its own: the WDSP channel has its own)
void DspUnit::Open()
{
    if(!isTx)
    {
        setQuiskRx(true);
        return;
    }
    if(txc)
        return;
    const TxWdsp *w = wdspTx();
    if(!w)
    {
        qWarning() << "TX: WDSP TXA not available";
        return;
    }
    // the FFTW plans of the TX filters (FFTW_PATIENT): from the wisdom file, made once
    const QRxWdsp *rw = wdsp();
    if(rw && rw->wisdomFile[0])
        rw->wisdomLoad(rw->wisdomFile);
    TxChain *t = new TxChain(w);
    if(!t->ok())
    {
        delete t;
        qWarning() << "TX: WDSP TXA channel not opened";
        return;
    }
    txc = t;
    txPushAll();
    txOn.store(true, std::memory_order_release);
    if(rw && rw->wisdomFile[0])
        rw->wisdomSave(rw->wisdomFile);
    qDebug() << "TX: WDSP TXA channel open";
}

void DspUnit::SetTxTest(bool on)
{
    if(txTest == on)
        return;
    txTest = on;
    txPushAll();
}

void DspUnit::txPushAll()
{
    if(!txc)
        return;
    txc->setMode(SdrMode == FDV ? (int)DIGU : (int)SdrMode);
    txc->setFilter(txFiltLow, txFiltHigh);
    txc->setEq(txEqRun && !txFdv && !txTest, txEqVal[0], txEqVal[1], txEqVal[2], txEqVal[3]);
    txc->setLeveler(txLevOn && !txFdv && !txTest, txLevTop, txLevAttack, txLevDecay, txLevHang);
    txc->setAlc(txAlcAttack, txAlcDecay, txAlcHang);
    txc->setComp(txCompOn && !txFdv && !txTest, txCompDb);
    txc->setCfc(txCfcOn && !txFdv && !txTest, txCfcDb);
    txc->setGate(txGateOn && !txFdv && !txTest, txGateDb);
    txc->setAmCarrier(txCarrier);
    remoteTxSync();                     // the remote mode: USB, the band to the server
}

void DspUnit::Close()
{
    // the transmitter: the WDSP channel is closed (its thread ends); the audio is stopped before
    if(isTx && txc)
    {
        txOn = false;
        delete txc;
        txc = 0;
    }
}

void DspUnit::AudioReset()
{
}

void DspUnit::SetMode(SDRMODE Mode)
{
    SdrMode = Mode;
    // FDV (FreeDV): the modem audio goes through as DIGU (WDSP's mode 8 is SPEC), without the
    // speech processing (EQ, leveler, CPDR, COMP, gate) - the ALC stays
    const bool fdvChanged = (txFdv != (Mode == FDV));
    txFdv = (Mode == FDV);
    if(txc)
    {
        txc->setMode(Mode == FDV ? (int)DIGU : (int)Mode);  // the SDRMODE numbers are the WDSP modes
        if(fdvChanged)
            txPushAll();
    }
    if(qrx)
        qrx->setDemod(qrxDemod(Mode));
    remoteSync();
    remoteTxSync();
    qDebug()<<"RX1_CHANNEL is set:"<<Mode;
}

SDRMODE DspUnit::GetMode()
{
    return SdrMode;
}

void DspUnit::SetDcBlock(bool Status)
{
}

void DspUnit::SetFilter(double low_frequency, double high_frequency, int taps, TRXMODE trx)
{
    if(trx == RX)
    {
        rxLow = low_frequency;
        rxHigh = high_frequency;
        if(qrx)
            qrx->setFilter(low_frequency, high_frequency);
        remoteSync();
    }
    else
    {
        txFiltLow = low_frequency;
        txFiltHigh = high_frequency;
        if(txc)
            txc->setFilter(low_frequency, high_frequency);
        remoteTxSync();                 // the remote mode: USB here, the band to the server
    }
}

void DspUnit::SetRxOutputGain(double Gain)
{
    outGain = Gain;
    if(qrx)
        qrx->setOutputGain(Gain);
}

void DspUnit::SetRx1Osc(double Freq)
{
	if(TrxMode == RX)
	{
		if(RitEnable)
			Freq += RitValue;
	}

    if(hwRxTuning)
    {
        emit rx1OscChanged(Freq);     // the device tunes RX0 to centre - Freq
        Freq = 0.0;
    }
    oscHz = Freq;
    if(qrx)
        qrx->setOsc(Freq);
}

void DspUnit::SetTxOsc(double Freq)
{
}

void DspUnit::SetSampleRate(double Rate)
{
	DspSamleRate = Rate;
}

void DspUnit::SetNr(bool Status)
{
    nrOn = Status;                  // QUISK receiver: the NR of WDSP (setNrMode)
    if(qrx)
        qrx->setNr(nrOn, nrType, nrPar);
}

void DspUnit::SetNrVals(int taps, int delay, double gain, double leak)
{
}

void DspUnit::SetTxCompandSt(int Param)
{
    txCfcOn = Param != 0;           // CPDR: the CFC (multiband compander) of WDSP
    if(txc)
        txc->setCfc(txCfcOn && !txFdv && !txTest, txCfcDb);
}

void DspUnit::SetTxAgcFF(bool on)
{
    txCompOn = on;                  // COMP: the compressor of WDSP
    if(txc)
        txc->setComp(txCompOn && !txFdv && !txTest, txCompDb);
}

void DspUnit::SetTxAgcFFCompression(double db)
{
    txCompDb = db;                  // 0 .. 20 dB
    if(txc)
        txc->setComp(txCompOn && !txFdv && !txTest, txCompDb);
}

void DspUnit::SetTxCompand(double Param)
{
    txCfcDb = Param * 10.0;         // CPDR slider 0 .. 1.0 -> CFC pre-compression 0 .. 10 dB
    if(txc)
        txc->setCfc(txCfcOn && !txFdv && !txTest, txCfcDb);
}

void DspUnit::SetTxSquelchSt(bool Status)
{
    txGateOn = Status;              // Gate: the TX squelch (AM squelch) of WDSP
    if(txc)
        txc->setGate(txGateOn && !txFdv && !txTest, txGateDb);
}

void DspUnit::SetTxSquelchVal(float Val)
{
    txGateDb = Val;                 // dB
    if(txc)
        txc->setGate(txGateOn && !txFdv && !txTest, txGateDb);
}

void DspUnit::SetAnf(bool Status)
{
    anfOn = Status;
    if(qrx)
        qrx->setAnf(anfOn, anfTaps, anfDelay, anfMu, anfGamma);
}

void DspUnit::SetANFvals(int taps, int delay, double gain, double leak)
{
}

void DspUnit::SetNB(bool Status)
{
    nbOn = Status;                  // QUISK receiver: WDSP anb on the IQ
    if(qrx)
        qrx->setNb(nbOn, nbThr);
}

void DspUnit::SetNBvals(double Val)
{
    nbThr = Val;                    // 0.165 x the Options value, as Thetis
    if(qrx)
        qrx->setNb(nbOn, nbThr);
}

void DspUnit::SetSdrOm(bool Status)
{
    nb2On = Status;                 // QUISK receiver: WDSP nob (NB2)
    if(qrx)
        qrx->setNb2(nb2On, nb2Thr);
}

void DspUnit::SetSdrOmvals(double Val)
{
    nb2Thr = Val;
    if(qrx)
        qrx->setNb2(nb2On, nb2Thr);
}

void DspUnit::SetBin(bool Status)
{
    binOn = Status;
    if(qrx)
        qrx->setBinaural(binOn);
}

void DspUnit::SetRxAgc(AGCMODE Mode)
{
    rxAgc = Mode;
    if(qrx)
        qrx->setAgcMode((int)Mode);
    remoteSync();
}

void DspUnit::SetRxAgcAttack(int Val)
{
}

void DspUnit::SetRxAgcDecay(int Val)
{
}

void DspUnit::SetRxAgcHang(int Val)
{
}

void DspUnit::SetRxAgcSlope(int Val)
{
}

void DspUnit::SetRxAgcHangThreshold(int Val)
{
}

void DspUnit::SetTxLevelerSt(bool on)
{
    txLevOn = on;
    if(txc)
        txc->setLeveler(txLevOn && !txFdv && !txTest, txLevTop, txLevAttack, txLevDecay, txLevHang);
}

void DspUnit::SetTxLevelerAttack(int ms)
{
    txLevAttack = ms;
    if(txc)
        txc->setLeveler(txLevOn && !txFdv && !txTest, txLevTop, txLevAttack, txLevDecay, txLevHang);
}

void DspUnit::SetTxLevelerHang(int ms)
{
    txLevHang = ms;
    if(txc)
        txc->setLeveler(txLevOn && !txFdv && !txTest, txLevTop, txLevAttack, txLevDecay, txLevHang);
}

void DspUnit::SetTxLevelerTop(double Val)
{
    txLevTop = Val;
    if(txc)
        txc->setLeveler(txLevOn && !txFdv && !txTest, txLevTop, txLevAttack, txLevDecay, txLevHang);
}

void DspUnit::SetTxLevelerDecay(int ms)
{
    txLevDecay = ms;
    if(txc)
        txc->setLeveler(txLevOn && !txFdv && !txTest, txLevTop, txLevAttack, txLevDecay, txLevHang);
}

void DspUnit::SetTxAlcAttack(int ms)
{
    txAlcAttack = ms;
    if(txc)
        txc->setAlc(txAlcAttack, txAlcDecay, txAlcHang);
}

void DspUnit::SetTxAlcDecay(int ms)
{
    txAlcDecay = ms;
    if(txc)
        txc->setAlc(txAlcAttack, txAlcDecay, txAlcHang);
}

void DspUnit::SetTxAlcHang(int Val)
{
    txAlcHang = Val;
    if(txc)
        txc->setAlc(txAlcAttack, txAlcDecay, txAlcHang);
}

void DspUnit::SetFixedAgc(double Val)
{
    agcFixedDb = Val;
    if(qrx)
        qrx->setFixedGainDb(Val);
    remoteSync();
}

void DspUnit::SetRxAgcTop(double Val)
{
    agcTopDb = Val;
    if(qrx)
        qrx->setAgcTopDb(Val);
    remoteSync();
}

void DspUnit::SetCorrectTXIQPhase(double Phase)
{
}

void DspUnit::SetCorrectTXIQGain(double Gain)
{
}

void DspUnit::SetPwsMode(int Val)
{
}

void DspUnit::SetWindow(Windowtype Wtype)
{
}

void DspUnit::SetSpectrumPolyphase(bool Status)
{
}

void DspUnit::SetTxEQ(int *p)
{
    for(int k = 0; k < 4; k++)
        txEqVal[k] = p[k];          // preamp, 400 Hz, 1.5 kHz, 6 kHz (dB)
    if(txc)
        txc->setEq(txEqRun && !txFdv && !txTest, txEqVal[0], txEqVal[1], txEqVal[2], txEqVal[3]);
}

void DspUnit::SetGrphTXEQcmd(bool Status)
{
    txEqRun = Status;
    if(txc)
        txc->setEq(txEqRun && !txFdv && !txTest, txEqVal[0], txEqVal[1], txEqVal[2], txEqVal[3]);
}

void DspUnit::SetGrphRxEQ(int *p)
{
    for(int k = 0; k < 4; k++)
        eqVal[k] = p[k];            // preamp, 400 Hz, 1.5 kHz, 6 kHz (dB)
    if(qrx)
        qrx->setEq(eqOn, eqVal[0], eqVal[1], eqVal[2], eqVal[3]);
}

void DspUnit::SetGrphRxEQcmd(bool Status)
{
    eqOn = Status;
    if(qrx)
        qrx->setEq(eqOn, eqVal[0], eqVal[1], eqVal[2], eqVal[3]);
}

void DspUnit::SetTxCarrierLevel(float Val)
{
    txCarrier = Val;                // AM carrier 0 .. 1
    if(txc)
        txc->setAmCarrier(txCarrier);
    remoteTxSync();
}

void DspUnit::SetSquelchVal(double Val)
{
    sqlDb = Val;
    if(qrx)
        qrx->setSquelch(sqlOn, sqlDb);
}

void DspUnit::SetSquelchState(bool Status)
{
    sqlOn = Status;
    if(qrx)
        qrx->setSquelch(sqlOn, sqlDb);
}

void DspUnit::SetTrx(TRXMODE Mode)
{
    TrxMode = Mode;
}

void DspUnit::SetAudioSize(unsigned int Size)
{
}

void DspUnit::ProcessSpectrum(float *pBuf)
{
}

void DspUnit::ProcessPanadapter(float *pBuf)
{
}

void DspUnit::ProcessPhase(float *pBuf, int Param)
{
}

void DspUnit::ProcessScope(float *pBuf, int Param)
{
}

float DspUnit::CalculateMeters(METERTYPE Meter)
{
    if(RemoteDsp::active.load(std::memory_order_relaxed) && RemoteDsp::owner.load(std::memory_order_relaxed) == this)
    {
        // the remote mode: the S-meter of the server's receiver (the same scale)
        if(Meter == SIGNAL_STRENGTH)
            return RemoteDsp::level.load();
        if(Meter == AVG_SIGNAL_STRENGTH)
            return RemoteDsp::levelAvg.load();
        return -200.0f;
    }
    if(qrxOn.load())
    {
        switch(Meter)
        {
        case SIGNAL_STRENGTH:     return qrx->signalStrength();
        case AVG_SIGNAL_STRENGTH: return qrx->avgSignalStrength();
        case ADC_REAL:            return qrx->adcImagDb();     // swapped as DttSP did
        case ADC_IMAG:            return qrx->adcRealDb();
        case AGC_GAIN:            return (float)qrx->agcGainDb();
        default:                  break;
        }
    }
    if(txc)
    {
        // the meters of WDSP TXA (dB); PWR: the output peak as a power ratio
        switch(Meter)
        {
        case MIC:     return (float)txc->meterDb(TxChain::M_MIC_PK);
        case PWR:     return (float)std::pow(10.0, 0.1 * txc->meterDb(TxChain::M_OUT_PK));
        case ALC:     return (float)txc->meterDb(TxChain::M_ALC_PK);
        case LEVELER: return (float)txc->meterDb(TxChain::M_LVLR_PK);
        case COMP:    return (float)txc->meterDb(TxChain::M_COMP_PK);
        case CPDR:    return (float)txc->meterDb(TxChain::M_CFC_PK);
        case ALC_G:   return (float)txc->meterDb(TxChain::M_ALC_GAIN);
        case LVL_G:   return (float)txc->meterDb(TxChain::M_LVLR_GAIN);
        default:      break;
        }
    }
    return -200.0f;
}

void DspUnit::AudioCallback(float* pInL, float* pInR, float* pOutL, float* pOutR, unsigned int FrameCount)
{
    if(txOn.load(std::memory_order_acquire))
    {
        // the transmitter: the microphone (left; the channels are the same) -> WDSP TXA -> IQ.
        // The device takes the IQ mirrored against the WDSP output (as it took the DttSP one):
        // left (I to the device) = -imag, right (Q) = real, so USB goes out as USB.
        static float wI[TxChain::MAX_BLOCK], wQ[TxChain::MAX_BLOCK];
        const int n = (int)qMin<unsigned int>(FrameCount, TxChain::MAX_BLOCK);
        txc->process(pInL, wI, wQ, n);
        for(int i = 0; i < n; i++)
        {
            pOutL[i] = -wQ[i];
            pOutR[i] = wI[i];
        }
        return;
    }
    if(RemoteDsp::active.load(std::memory_order_relaxed) && RemoteDsp::owner.load(std::memory_order_relaxed) == this)
    {
        // the remote mode: the input is the audio of the server's receiver (both channels; its
        // filter, AGC and demodulation): here the audio stage of the own chain - NR / ANF / EQ as
        // set in the program, the volume, the pan (the same output order as below)
        if(qrx)
        {
            qrx->processAudio(pInR, pOutR, pOutL, (int)FrameCount);
            return;
        }
        const float g = (float)outGain;
        for(unsigned int i = 0; i < FrameCount; i++)
            pOutL[i] = pOutR[i] = pInR[i] * g;
        return;
    }
    if(qrxOn.load(std::memory_order_relaxed))
    {
        // the receiver order: I (real) = the right input, Q (imag) = the left; its output: the
        // right channel = the real part side of the pan (cos), the left = sin
        qrx->process(pInR, pInL, pOutR, pOutL, (int)FrameCount);
        return;
    }
    std::memset(pOutL, 0, sizeof(float) * FrameCount);
    std::memset(pOutR, 0, sizeof(float) * FrameCount);
}

void DspUnit::run()
{
}

void DspUnit::SetPanaramaOn(bool on)
{
    Q_UNUSED(on);
}

double DspUnit::SineWave(float* Buf, int Samples, double Phase, double Freq)
{
	double phase_step = Freq/DspSamleRate*2*DSP_PI;
	double cosval = cos(Phase);
	double sinval = sin(Phase);
	double cosdelta = cos(phase_step);
	double sindelta = sin(phase_step);
	double tmpval;

	for(int i = 0; i < Samples; i++ )
	{
		tmpval = cosval*cosdelta - sinval*sindelta;
		sinval = cosval*sindelta + sinval*cosdelta;
		cosval = tmpval;

		Buf[i] = (float)(sinval);
		Phase += phase_step;
	}
	return Phase;
}

double DspUnit::CosineWave(float* Buf, int Samples, double Phase, double Freq)
{
	double phase_step = Freq/DspSamleRate*2*DSP_PI;
	double cosval = cos(Phase);
	double sinval = sin(Phase);
	double cosdelta = cos(phase_step);
	double sindelta = sin(phase_step);
	double tmpval;

	for(int i = 0; i < Samples; i++ )
	{
		tmpval = cosval*cosdelta - sinval*sindelta;
		sinval = cosval*sindelta + sinval*cosdelta;
		cosval = tmpval;

		Buf[i] = (float)(cosval);

		Phase += phase_step;
	}

	return Phase;
}

void DspUnit::ScaleBuffer(float *InBuf, float *OutBuf, int Samples, float Scale)
{
	for(int i = 0; i < Samples; i++)
		OutBuf[i] = InBuf[i] * Scale;
}

// each tone 0.45 (PEP 0.9, -0.9 dBFS): the peaks of the two tones stay below the ALC (0 dBFS) -
// at 0.5 + 0.5 the TX filter ripple took them over it and the ALC gain moved with the envelope
static const double TWO_TONE_AMP = 0.45;

void DspUnit::SineWave2Tone(float* buf, int samples, double phase1, double phase2, double freq1, double freq2, double *updated_phase1, double *updated_phase2)
{
	double phase_step1 = freq1/DspSamleRate*2*DSP_PI;
	double cosval1 = cos(phase1);
	double sinval1 = sin(phase1);
	double cosdelta1 = cos(phase_step1);
	double sindelta1 = sin(phase_step1);

	double phase_step2 = freq2/DspSamleRate*2*DSP_PI;
	double cosval2 = cos(phase2);
	double sinval2 = sin(phase2);
	double cosdelta2 = cos(phase_step2);
	double sindelta2 = sin(phase_step2);
	double tmpval;

	for(int i = 0; i < samples; i++ )
	{
		tmpval = cosval1*cosdelta1 - sinval1*sindelta1;
		sinval1 = cosval1*sindelta1 + sinval1*cosdelta1;
		cosval1 = tmpval;

		tmpval = cosval2*cosdelta2 - sinval2*sindelta2;
		sinval2 = cosval2*sindelta2 + sinval2*cosdelta2;
		cosval2 = tmpval;

		buf[i] = (float)(sinval1*TWO_TONE_AMP + sinval2*TWO_TONE_AMP);

		phase1 += phase_step1;
		phase2 += phase_step2;
	}

	(*updated_phase1) = phase1;
	(*updated_phase2) = phase2;
}

void DspUnit::CosineWave2Tone(float* buf, int samples, double phase1, double phase2, double freq1, double freq2, double *updated_phase1, double *updated_phase2)
{
	double phase_step1 = freq1/DspSamleRate*2*DSP_PI;
	double cosval1 = cos(phase1);
	double sinval1 = sin(phase1);
	double cosdelta1 = cos(phase_step1);
	double sindelta1 = sin(phase_step1);

	double phase_step2 = freq2/DspSamleRate*2*DSP_PI;
	double cosval2 = cos(phase2);
	double sinval2 = sin(phase2);
	double cosdelta2 = cos(phase_step2);
	double sindelta2 = sin(phase_step2);
	double tmpval;

	for(int i=0; i<samples; i++ )
	{
		tmpval = cosval1*cosdelta1 - sinval1*sindelta1;
		sinval1 = cosval1*sindelta1 + sinval1*cosdelta1;
		cosval1 = tmpval;

		tmpval = cosval2*cosdelta2 - sinval2*sindelta2;
		sinval2 = cosval2*sindelta2 + sinval2*cosdelta2;
		cosval2 = tmpval;

		buf[i] = (float)(cosval1*TWO_TONE_AMP + cosval2*TWO_TONE_AMP);

		phase1 += phase_step1;
		phase2 += phase_step2;
	}

	(*updated_phase1) = phase1;
	(*updated_phase2) = phase2;
}

double DspUnit::Boxmuller(double m,double s)
{
	double x1,x2,w,y1;
	if (use_last)
	{
		y1 = y2;
		use_last = false;
	}
	else
	{
		do
		{
			x1 = (2.0 * ((rand()%1000)/1000.0) - 1.0);
			x2 = (2.0 * ((rand()%1000)/1000.0) - 1.0);
			w = x1 * x1 + x2 * x2;
		} while ( w >= 1.0);

		w = qSqrt((-2.0 * qLn(w))/w);
		y1 = x1 * w;
		y2 = x2 * w;
		use_last = true;
	}

	return( m + y1 * s );
}

void DspUnit::Noise(float* buf, int samples)
{
	for(int i=0; i<samples; i++)
	{
		buf[i] = (float)Boxmuller(0.0,0.2);
	}
}

void DspUnit::Triangle(float* buf, int samples, double freq)
{
	double step = freq/DspSamleRate*2*tri_direction;
	for(int i=0; i<samples; i++)
	{
		buf[i] = (float)tri_val;
		tri_val += step;
		if(tri_val >= 1.0 || tri_val <= -1.0)
		{
			step = -step;
			tri_val += 2*step;
			if(step < 0)
				tri_direction = -1;
			else
				tri_direction = 1;
		}
	}
}

void DspUnit::Sawtooth(float* buf, int samples, double freq)
{
	double step = freq/DspSamleRate*saw_direction;
	for(int i=0; i<samples; i++)
	{
		buf[i] = (float)saw_val;
		saw_val += step;

		if(saw_val >= 1.0)
			saw_val -= 2.0;
		if(saw_val <= -1.0)
			saw_val += 2.0;
	}
}

void DspUnit::ClearBuffer(float *buf, int samples)
{
	memset(buf, 0, samples*sizeof(float));
}

double DspUnit::SamleRate()
{
	return DspSamleRate;
}

void DspUnit::OnGlitchCompChanged(QByteArray p)
{
	GlitchBufTxIn = p.data()[0];
	GlitchBufTxOut =p.data()[1];
	GlitchBufRxIn = p.data()[2];
	GlitchBufRxOut = p.data()[3];
}

void DspUnit::SetRx1On(bool on)
{
    Q_UNUSED(on);                   // the QUISK receiver is always on
}

// Balance (pan) of this receiver is used only while two receivers are heard;
// otherwise it is centred
void DspUnit::setPanActive(bool on)
{
	isRx2On = on;
    panPos = on ? Rx1Bal/100.0 : 0.5;
    if(qrx)
        qrx->setPan(panPos);
}

void DspUnit::SetRx1Volume(int Val)
{
    outGain = Val/100.0;
    if(qrx)
        qrx->setOutputGain(outGain);
}

void DspUnit::SetRx1Balance(int Val)
{
	Rx1Bal = Val;
	if(isRx2On)
	{
        panPos = Val/100.0;
        if(qrx)
            qrx->setPan(panPos);
	}
}

void DspUnit::SetRitEnable(bool state)
{
	RitEnable = state;
}

void DspUnit::SetRitValue(int value)
{
	RitValue = -value;
}
