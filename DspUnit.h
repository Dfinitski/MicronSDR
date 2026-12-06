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

#ifndef DSPUNIT_H_
#define DSPUNIT_H_

#include <QtGui>
#include <QFuture>
#ifdef _MSC_VER // Windows
#include <process.h>
#include "qt_windows.h"
#else // Linux
#include <unistd.h>
#include <sys/stat.h>
#include <sys/types.h>
#endif /*_MSC_VER*/
#ifdef _WIN32
#include <qt_windows.h>	// BYTE, DWORD, ...: Qt 5 brought windows.h in with <QtGui>, Qt 6 does not
#endif
#include "Defines.h"
#include "ThreadFunc.h"
#include "DspTypes.h"
#include "TxChain.h"
#include "QRxChain.h"
#include <atomic>

const double DSP_PI = 3.1415926536;

typedef enum {
    RX_PANARAMA_CHANNEL = 0,
    RX1_CHANNEL = 1,
    RX2_CHANNEL = 2
} DspChannels;

typedef enum
{
    PIN_12	= 0x08,
    DASH	= 0x10,
    DOT		= 0x20,
    PA_DATA	= 0x40,
    PIN_11	= 0x80,
}STATUS_PIN;

class DspUnit : public QThread
{
    Q_OBJECT

	private:
		bool isRx2On;
		int Rx1Bal, Rx2Bal;

		int RitValue;
		bool RitEnable;
		bool hwRxTuning;	// the receiver offset is done by the hardware (Micron-TRX RX0)

		// transmitter (the unit made with tx = true): the WDSP TXA channel
		TxChain *txc;                     // set once (Open)
		std::atomic<bool> txOn;           // txc ready (for the audio thread)
		bool isTx;
		bool txEqRun;
		int txEqVal[4];
		bool txCompOn, txCfcOn, txGateOn, txLevOn;
		double txCompDb, txCfcDb, txGateDb, txLevTop;
		int txLevAttack, txLevDecay, txLevHang, txAlcAttack, txAlcDecay, txAlcHang;
		double txFiltLow, txFiltHigh, txCarrier;
		void txPushAll();
		bool txFdv;                       // mode FDV: no speech processing (the modem audio)
		bool txTest = false;              // TONE / 2 TONE: no speech processing either (a clean test signal)

		// Receiver DSP of QUISK (QRxChain): filters, demodulation, AGC and S-meter of this
		// receiver instead of DspUnit (Options -> DSP -> Receiver). The settings below are kept
		// so the chain gets them all when it is made.
		QRxChain *qrx;
		std::atomic<bool> qrxOn;
		double agcTopDb, agcFixedDb, outGain, panPos, oscHz;
		// receiver functions of WDSP (QUISK receiver only)
		bool nbOn, nb2On, anfOn, nrOn, binOn, sqlOn, eqOn;
		double nbThr, nb2Thr, sqlDb, anfMu, anfGamma;
		NrParams nrPar;                 // the NR settings (NNR, DFNNR, NR2), NrSettings.h
		int anfTaps, anfDelay, nrType, eqVal[4];
		void qrxPushAll();
		static int qrxDemod(SDRMODE m);
	public:
		// QUISK receiver on / off (receivers only, not the transmitter DSP)
		void setQuiskRx(bool on);
		bool quiskRx() const { return qrxOn.load(); }
		void setQuiskAgcLookAhead(double ms) { agcLookMs = ms; if(qrx) qrx->setAgcLookAheadMs(ms); remoteSync(); }
		// the remote mode (RemoteDsp.h): the receiver settings of this DspUnit to the server
		void remoteSync();
		// the transmitter (isTx), the remote mode: the server gets the mode and the pass band, the
		// WDSP TXA keeps them (MicronTrx takes the processed audio out of its output);
		// remoteTxRestore: its mode and filter set again (after the remote mode)
		void remoteTxSync();
		void remoteTxRestore();
		double quiskRxDelayMs() const { return qrx ? qrx->delayMs() : 0.0; }
		int quiskRxTaps() const { return qrx ? qrx->filterTaps() : 0; }
		int quiskRxRate() const { return qrx ? qrx->filterRate() : 0; }
		// noise at the AGC input (dB, -200: none) and the filter of the QUISK receiver
		double quiskAgcInNoiseDb() const { return (qrx && qrxOn.load()) ? qrx->agcInNoiseDb() : -200.0; }
		double quiskFilterBwHz() const { return qrx ? qrx->filterHighHz() - qrx->filterLowHz() : 0.0; }
		bool quiskSsbDemod() const { return qrx && qrx->demodMode() == QRxChain::DemodSSB; }
		// WDSP library (libwdsp_avx2.dll or libwdsp.dll + libfftw3-3.dll): loaded once; 0 = none
		static const QRxWdsp *wdsp();
		static QString wdspInfo();          // what was loaded (for Options)
		bool wdspReady() const { return qrx && qrx->wdspReady(); }
		unsigned wdspUnderruns() const { return qrx ? qrx->postUnderruns() : 0; }
		// NR of the QUISK receiver: QRxChain::NrType (NNR, DFNNR, NR2) and the settings of the three
		void setNrMode(int type, const NrParams &p);
		// ANF of WDSP: taps, delay, two_mu (1e-4 typical), gamma (leakage, 0.1 typical)
		void setAnfWdsp(int taps, int delay, double mu, double gamma);
	private:
		double agcLookMs;
	public:
		// Micron-TRX: SetRx1Osc() does not shift the DSP oscillator; the offset of the
		// receiver from the panorama centre goes to the device (rx1OscChanged) and RX0
		// is tuned to the receiver frequency itself.
		void setHwRxTuning(bool on) { hwRxTuning = on; }

		SDRMODE SdrMode;

		int		GlitchBufTxIn;
		int		GlitchBufTxOut;
		int		GlitchBufRxIn;
		int		GlitchBufRxOut;

		double DspSamleRate;
		double SamleRate();

		int DurationMsec;
		bool IsRunningThreadCWTone;

		// tx = false: a receiver (QUISK, QRxChain); tx = true: the transmitter (WDSP TXA)
		DspUnit(void *UsrData = 0, QObject *parent = 0, bool tx = false);
		~DspUnit();
		QString libraryFile() const;
		// last receive settings (for the second receiver to start with)
		double rxLow, rxHigh;
		AGCMODE rxAgc;
		void copyRxSettingsFrom(DspUnit *src);

		void *UserData;
		bool isLoad;
		TRXMODE TrxMode;

		BYTE DashDot;

		void Open();
		void Close();
		void AudioReset();
		void SetMode(SDRMODE Mode);
		SDRMODE GetMode();
		void SetDcBlock(bool Status);
		void SetFilter(double low_frequency, double high_frequency, int taps, TRXMODE trx);
		void SetRxOutputGain(double Gain);
		void SetRx1Osc(double Freq);
		void SetTxOsc(double Freq);
		void SetSampleRate(double Rate);
		void SetNr(bool Status);
		void SetNrVals(int taps, int delay, double gain, double leak);
		void SetTxCompandSt(int Param);
		void SetTxCompand(double Param);
		void SetTxAgcFF(bool on);                 // speech processor (feed-forward AGC)
		void SetTxAgcFFCompression(double db);
		void SetTxSquelchSt(bool Status);
		void SetTxSquelchVal(float Val);
		void SetAnf(bool Status);
		void SetANFvals(int taps, int delay, double gain, double leak);
		void SetNB(bool Status);
		void SetNBvals(double Val);
		void SetSdrOm(bool Status);
		void SetSdrOmvals(double Val);
		void SetBin(bool Status);
		void SetRxAgc(AGCMODE Mode);
		void SetRxAgcAttack(int Val);
		void SetRxAgcDecay(int Val);
		void SetRxAgcHang(int Val);
		void SetRxAgcSlope(int Val);
		void SetRxAgcHangThreshold(int Val);
		void SetTxAlcHang(int Val);               // ms
		void SetTxAlcAttack(int ms);
		void SetTxAlcDecay(int ms);
		void SetTxLevelerDecay(int ms);
		void SetTxLevelerTop(double Val);         // dB
		void SetTxLevelerSt(bool on);
		void SetTxLevelerAttack(int ms);
		void SetTxLevelerHang(int ms);
		void SetFixedAgc(double Val);
		void SetRxAgcTop(double Val);
		void SetCorrectTXIQPhase(double Phase);
		void SetCorrectTXIQGain(double Gain);
		void SetPwsMode(int Val);
		void SetWindow(Windowtype Wtype);
		void SetSpectrumPolyphase(bool Status);
		void SetTxEQ(int *p);
		void SetGrphTXEQcmd(bool Status);
		void SetGrphRxEQ(int *p);
		void SetGrphRxEQcmd(bool Status);
		void SetTxCarrierLevel(float Val);
		void SetSquelchVal(double Val);
		void SetSquelchState(bool Status);
		void SetTrx(TRXMODE Mode);
		void SetAudioSize(unsigned int Size);
		void ProcessSpectrum(float *pBuf);
		void ProcessPanadapter(float *pBuf);
		void ProcessPhase(float *pBuf, int Param);
		void ProcessScope(float *pBuf, int Param);
		float CalculateMeters(METERTYPE Meter);
		void AudioCallback(float* pInL, float* pInR, float* pOutL, float* pOutR, unsigned int FrameCount);
		// transmitter unit: microphone silence while receiving (keeps the TX DSP flushed)
		void txIdle(unsigned int n) { if(txOn.load(std::memory_order_acquire)) txc->idle((int)n); }
		bool isTransmitter() const { return isTx; }
		void SetTxTest(bool on);          // TONE / 2 TONE: EQ, leveler, CPDR, COMP, gate off while on
		TxChain *txChain() const { return txOn.load(std::memory_order_acquire) ? txc : 0; }   // PureSignal (PsUnit)
		static const TxWdsp *wdspTx();      // the TXA functions of WDSP (0: not available)
		void run();

		void SetPanaramaOn(bool on);
		void SetRx1On(bool on);

		double SineWave(float* Buf, int Samples, double Phase, double Freq);
		double CosineWave(float* Buf, int Samples, double Phase, double Freq);
		void ScaleBuffer(float *InBuf, float *OutBuf, int Samples, float Scale);

		void SineWave2Tone(float* buf, int samples, double phase1, double phase2, double freq1, double freq2, double *updated_phase1, double *updated_phase2);
		void CosineWave2Tone(float* buf, int samples, double phase1, double phase2, double freq1, double freq2, double *updated_phase1, double *updated_phase2);

		bool use_last;
		double Boxmuller(double m,double s);
		void Noise(float* buf, int samples);

		int tri_direction;
		double tri_val;
		void Triangle(float* buf, int samples, double freq);

		double saw_val;
		int saw_direction;
		void Sawtooth(float* buf, int samples, double freq);

		void ClearBuffer(float *buf, int samples);

public slots:
		void OnGlitchCompChanged(QByteArray p);

		// pan of this receiver: active only while both receivers are heard
		void setPanActive(bool on);
		void SetRx1Volume(int Val);
		void SetRx1Balance(int Val);

		void SetRitEnable(bool state);
		void SetRitValue(int value);


signals:
		void TrxModeChanged(bool TxMode);
		void rx1OscChanged(double Freq);	// DSP oscillator value the program wanted (= -offset)
};

#endif /* DSPUNIT_H_ */
