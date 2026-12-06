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

#ifndef SDRPLUGIN_H
#define SDRPLUGIN_H

#include <QtGlobal>

#include <QtWidgets/QWidget>


#  if defined (__GNUC__) && defined(__unix__)
typedef unsigned char  BYTE;
typedef unsigned short  WORD;
typedef unsigned long  DWORD;
typedef int BOOLEAN;
typedef unsigned int UINT_PTR;
typedef long LONG;
#  elif defined WIN32
#include <qt_windows.h>
#  endif

#include "ui_Options.h"
#include "../Options.h"
#include "../Defines.h"
#include "PortAudio/pa19.h"
#include "MicronTrx/MicronTrx.h"
#include <functional>

#include <QtWidgets>

typedef enum
{
	SUNSDR = 0
}SDR_DEVICE;

class SdrPlugin : public QWidget
{
		Q_OBJECT

		double CalibrateFreq;
        double Sun2CalibrateFreq;
		double FreqDDS;

	public:
        SdrPlugin(Options *pOpt, StreamCallback *pCallBack, StreamCallback *pCallBack4, void *UsrData = 0, QWidget *parent = 0);
		~SdrPlugin();

		PLUGIN_OPTIONS OptPlug;
		void SetSdrType(SDR_DEVICE Type);
		SDR_DEVICE GetSdrType();

		void SetPreamp(int Preamp);
		// Attenuator 0..31 dB (UCP 34) and LNA (UCP 36) directly (Auto ATT)
		void setAttLna(int attDb, bool lna) { pTrx->setAttLna(attDb, lna); }
		// What the device reports it uses (UCP 34 / 36) and since when (monoMs); att -1 = not known
		void attEcho(int *att, bool *lna, qint64 *sinceMs) const { pTrx->attEcho(att, lna, sinceMs); }
		void SetExtCtrl(DWORD ExtData);
		void SetDdsFreq(double Freq);
		float GetDdsFreq();
		void SetTrxMode(bool Mode);
		void Close();
		int  Start();
		void Stop();
		// sound card settings changed: only the audio stream is restarted, the device keeps running
		void stopAudio();
		int  startAudio();
		bool IsStart();
		void SetDdsCalibrate(double val);

		// Audio thread: RX IQ from the device instead of the sound card input
		int readRxIq(float *pI, float *pQ, int count) { return pTrx->readRx0(pI, pQ, count); }
		// Second receiver (RX2 of the program) = RX1 of the device; read right after readRxIq()
		int readRx2Iq(float *pI, float *pQ, int count) { return pTrx->readRx1(pI, pQ, count); }
		void setRx2On(bool on) { pTrx->setRx1(on); }
		// Transmitter (TX0, UCP 45 / 30..33 / 37)
		void setPcPtt(bool on) { pTrx->setPcPtt(on); }
		void setTxFreq(qint64 hz) { pTrx->setTxFreq(qRound64(hz * cal())); }
		// the TX frequency of the program now (Hz, before the calibration): taken at every change
		// of the receiver frequencies, so the UCP that carries them carries it too
		std::function<qint64()> txFreqFn;
		void setTxLevel(int level) { pTrx->setTxLevel(level); }
		void setTxDelay(int ms) { pTrx->setTxDelay(ms); }	// UCP 58
		void setSpeaker(bool on) { pTrx->setSpeaker(on); }	// UCP 43
		bool adcClip() { return pTrx->adcClipNow(); }		// RX0 CLIP byte as it is (1 = ADC overload)
		int  outPowerByte() { return pTrx->outPowerByte(); }	// UCP 48 (bit 7 = decimal point, 0..127 W)
		int  swrByte() { return pTrx->swrByte(); }				// UCP 49 (SWR x 10)
		void setCwMode(bool on) { pTrx->setCwMode(on); }	// UCP 46: CW (the device keys, no TX0)
		void setCwKey(bool on) { pTrx->setCwKey(on); }		// UCP 47: CW key from the PC
		void setKeyer(const MicronTrx::KeyerSettings &k) { pTrx->setKeyer(k); }	// UCP 50..57, 59
		void setTxActive(bool on) { pTrx->setTxActive(on); }
		void writeTxIq(const float *pI, const float *pQ, int count) { pTrx->writeTx(pI, pQ, count); }
		// Audio codec NAU8810 of the device (Options -> SDR -> Audio): microphone (CDC), speaker (CDA)
		void setCodec(bool mic, bool spk, bool boost20) { pTrx->setCodec(mic, spk, boost20); }
		void setCodecVolume(int pct) { pTrx->setCodecVolume(pct); }
		void setCodecLoopback(bool on) { pTrx->setCodecLoopback(on); }
		void setCodecDacRight(bool on) { pTrx->setCodecDacRight(on); }	// 0..100 (100 = +6 dB)
		bool codecMicOn() const { return pTrx->codecMicOn(); }
		int  codecState() const { return pTrx->codecState(); }
		bool codecPending() const { return pTrx->codecPending(); }	// options changed: at the next Start		// MicronTrx::CODEC_ST_*
		int  codecCdrFormat() const { return pTrx->codecCdrFormat(); }	// 0 A, 1 B, 2 C
		float codecMicDb() const { return pTrx->codecMicDb(); }		// the CDC level, dBFS
		int devUcpStat(int i) const { return pTrx->devUcpStat(i); }
		// PureSignal (PsUnit): the device side of MicronTrx
		void setPsArmed(bool on) { pTrx->setPsArmed(on); }
		bool psArmed() const { return pTrx->psArmed(); }
		bool psPop(MicronTrx::PsRec &r) { return pTrx->psPop(r); }
		void setPsAtt(bool autoAtt, int db) { pTrx->setPsAtt(autoAtt, db); }
		int  psAttDb() const { return pTrx->psAttDb(); }
		MicronTrx::PsStat psStat() { return pTrx->psStat(); }	// UCP 15 / 16 / 17 from the device
		void writeCodecSpk(const float *x, int count) { pTrx->writeCodecSpk(x, count); }
		int  readCodecMic(float *out, int count) { return pTrx->readCodecMic(out, count); }

		// Low-latency audio (Options -> Audio -> Low latency)
		void setRxMarginMs(int ms) { pTrx->setRxMargin(ms * 48); }    // RX0 ring margin (48 kHz)
		int  rxRingMs() const { return pTrx->rxFillSamples() / 48; }   // RX0 ring fill now, ms
		unsigned rxUnderruns() const { return pTrx->rxUnderrunsTotal(); }
		double audioOutLatencyMs() const { return pAudio->outputLatencyMs(); }
		bool audioExclusive() const { return pAudio->exclusiveActive(); }
		QString audioApi() const { return pAudio->hostApiName(); }
		double audioDeviceRate() const { return pAudio->deviceRate(); }     // 48000 or 44100
		int  audioBufferFrames() const { return 0x100 << OptPlug.cbPaBufferSizeIndex; }
		bool devicePtt() const { return pTrx->devicePtt(); }
		// The remote mode (micron-server instead of the USB): set before Start()
		void setRemote(const QString &host, int port, const QString &password) { pTrx->setRemote(host, port, password); }
		void clearRemote() { pTrx->clearRemote(); }
		bool remoteWanted() const { return pTrx->remoteWanted(); }
		bool isRemote() const { return pTrx->isRemote(); }
		int remoteFramePeriodMs() const { return pTrx->remoteFramePeriodMs(); }	// v402
		QString remoteStatus() const { return pTrx->remoteStatus(); }
		bool remoteTxAllowed() const { return pTrx->remoteTxAllowed(); }
		int remoteAccess() const { return pTrx->remoteAccess(); }	// 0 control RX, 1 RX + TX, 2 watching
		void remoteResync() { pTrx->remoteResync(); }
		void remoteCommand(const QString &c) { pTrx->remoteCommandOut(c); }

		// Panorama: newest band scope frame with its settings (FPGA scale); true if new
		bool readBs0Frame(MicronTrx::Bs0Frame *f) { return pTrx->getBs0Frame(f, &lastBs0Frame); }
		// The panorama coordinate system covers the widest band scope (1536 kHz);
		// the zoom selects the window, and the band scope follows it (setPanoramaView)
		static int panoramaSpanHz() { return MicronTrx::bs0SpanHz(MicronTrx::BS0_RATES - 1); }
		// Window shown on the screen -> band scope rate and centre (constant resolution)
		// pixels: the width of the panorama (the remote mode: the server sends one point per pixel)
		void setPanoramaView(double centerHz, double spanHz, int pixels = 0);
		// Band scope rate and centre chosen for the view (band button memory), and set them back
		int    panoramaRate() const { return viewRate; }
		qint64 panoramaCenter() const { return viewCenter; }
		void   setPanoramaState(qint64 centerHz, int rate);
		// Band scope frame period code (UCP byte 41): 0 = 100 ms, 1 = 50 ms, 2 = 25 ms
		void setBs0Period(int code) { pTrx->setBs0Period(code); }
		void setRemoteScopeMs(int ms) { pTrx->setRemoteScopeMs(ms); }
		void setRemoteQuality(int q) { pTrx->setRemoteQuality(q); }
		int remoteRxRate() const { return pTrx->remoteRxRate(); }	// bytes / s
		int remoteTxRate() const { return pTrx->remoteTxRate(); }
		int remoteRtt() const { return pTrx->remoteRtt(); }
		// Device frequency = program frequency x this (DDS calibration); the remote mode: 1 - the
		// calibration of the remote transceiver is the server's (micron-server "cal")
		double frequencyCalibration() const { return cal(); }
		double cal() const { return (pTrx && pTrx->isRemote()) ? 1.0 : CalibrateFreq; }
		// Options -> Firmware: the USB connection is closed (the bootloader opens the device);
		// Start opens it again as the first time
		void closeDevice();
		// a ready packet over the open USB connection of the receiver (false: not open)
		bool sendPacket(const QByteArray &p);

        void setCalGen(bool Mode);
        void setVhfOsc(quint32 freq);
        void setUhfOsc(quint32 freq);
        void setMute(bool status);
        void setXvAnt(int Mode);

	private:
		Ui::OptionsClass *pUi;
		Options *pOptions;
		bool isStarted;
		double rxOffset;		// receiver offset from the panorama centre, Hz
		double rx2Offset;		// second receiver offset from the panorama centre, Hz
		quint32 lastBs0Frame;
		int    viewRate;		// band scope rate chosen for the view
		qint64 viewCenter;		// band scope centre chosen for the view
		void updateFrequencies();
		SDR_DEVICE SdrType;
		StreamCallback *AudioCallBack;
		StreamCallback *AudioCallBack4;

    public:
		pa19 *pAudio;
        MicronTrx    *pTrx;

    public slots:
		// DSP oscillator the program wanted for the receiver (= -offset), see DttSP::SetRx1Osc
		void SetRx1Osc(double Freq);
		// Same for the second receiver (DttSP2::SetRx1Osc), tunes the device RX1
		void SetRx2Osc(double Freq);
		// Panorama centre and receiver offset together, one device update: moving the panorama
		// with the receiver at a fixed frequency must not send a wrong RX0 in between
		void setRxTuning(double ddsHz, double offsetHz);
        void onSdrPluginChanged(QString path);
        void onSdrShowConfig();
        void OnModeChanged(int mode);
        void OnTuneChanged(int Freq);
        void SoundCardSampleRateChanged(int rate);

	private slots:
		void onPaDriverChanged(int Index);
		void onSdrTypeChanged(int Index);
		void onS2ChangeBuffers(int NumBuffers);

	signals:
		void PttChanged(bool);
		void devicePttChanged(bool);		// UCP 42 (the device transmits / its own PTT)
		void DashChanged(bool);
		void DotChanged(bool);
		void sunsdrConnectInfo(QString);
		void linkState(bool up, QString info);	// connection to the device lost / restored
        void AdcChanged(int, int);
        void forceStop();
        void Start(bool);
        void ChangeMode(int);
        void DDSChanged(long);
        void TuneChanged(long);
};

#endif // SDRPLUGIN_H
