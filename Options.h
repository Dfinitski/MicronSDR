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

#ifndef OPTIONS_H
#define OPTIONS_H

#include <QtGlobal>

#include <QStandardPaths>

#include <QWidget>
#include <QRadioButton>
#include <QDesktopServices>
#include <QMessageBox>
#include <QDebug>
#include <QFileDialog>
#include <QProcess>
#include <QFileInfo>
#include "ui_Options.h"
#include <QSysInfo>
#include <QDir>
#include <QPlainTextEdit>

#include "Defines.h"
#include "Cat/QextSerialPort/qextserialport.h"
#include "Cat/QextSerialPort/qextserialenumerator.h"

class Options : public QWidget
{
		Q_OBJECT

		QStringList arguments;
		QFileInfo FileInfo;

		QProcess *pProg0;
		QProcess *pProg1;
		QProcess *pProg2;
		QProcess *pProg3;
		QProcess *pProg4;
		QByteArray GlitchBuf;

		QString DirProg0;
		QString DirProg1;
		QString DirProg2;
		QString DirProg3;
		QString DirProg4;

		QString pathDefaultWaveIQ;
		QString pathDefaultWaveIQDefault;

        //QSerialPort	*pPttPort;
        //QSerialPort	*pKeyPort;
        //QSerialPort	*pAddKeyPort;
        QextSerialPort	*pPttPort;
        QextSerialPort	*pKeyPort;

	public:
		Options(QWidget *parent = 0);
		~Options();

		Ui::OptionsClass ui;

		// Audio tab, "Low latency" box (made in code, where the SunSDR box was)
		QGroupBox *gbLowLatency;
		QCheckBox *chbWasapiExclusive;     // WASAPI exclusive mode of the speaker stream
		QSpinBox  *sbRxMarginMs;           // RX0 ring margin, ms
		QLabel    *lbAudioLatency;         // latency of each stage, updated by the main window
		// Audio tab, "Audio codec" box: the NAU8810 of Micron-TRX (microphone / speaker of the device)
		QGroupBox *gbCodec;
		QCheckBox *chbCodecMic;            // the microphone through the codec (the sound card one not used)
		QCheckBox *chbCodecSpk;            // the speaker through the codec (the sound card plays as well)
		QCheckBox *chbCodecBoost;          // the microphone +20 dB in the codec (PGA boost)
		QCheckBox *chbCodecLoop;           // test: microphone -> speaker inside the codec (not saved)
		QCheckBox *chbCodecDacR;           // test: the DAC data from the right I2S slot (not saved)
		QLabel    *lbCodecState;  // the codec: checking / OK + the microphone level / no answer
		QLabel *lbCodecDev;      // the device counters: UCP 15 / 16 / 17
		QSpinBox *sbCodecTrim;   // the codec speaker level trim, dB
		QSlider *slKeyerSpeed;   // Options -> Keyer: the speed (sbKeyerSpeed hidden, the value)

		// DSP tab, NR box: a hint (v385: the NR is set at the NR button of the main window)
		QLabel    *lbNrHint;
		// DSP tab, AGC box: the QUISK AGC
		QSpinBox  *sbAgcLookMs;            // AGC look-ahead, ms (per mode group)
		QLabel    *lbRxDspInfo;            // the receiver filter now: taps, rate, delay
		QLabel    *lbQAgcMax, *lbQAgcNoise, *lbQAgcNow;
		QSpinBox  *sbQAgcMax;              // maximum AGC gain = gain at RF 0 dB (AGC off: the gain)
		QSpinBox  *sbQAgcNoise;            // Auto RF target: noise at the output, dB re the AGC level
		QCheckBox *chbQAgcAutoRf;          // Auto RF: the RF slider follows the panorama noise floor
		QCheckBox *chbQAgcNormNoise;       // Auto RF: the same noise loudness in every filter width
		// Firmware page (after Keyer): the Micron-TRX bootloader
		class FwLoader *fwLoader;
		// Tx/Rx page, FreeDV box: the callsign sent at the end of each FreeDV transmission
		QLineEdit *leFdvCall;
		QCheckBox *chbFdvFreeText;	// 1600 / 700D / 700E: the free text panel (60) instead of the 8 characters
		// Remote page (the last one), TCI box: the TCI server (TciServer)
		QWidget        *pageRemote;
		QGroupBox      *gbTci;
		QCheckBox      *chbTciEnable;      // the server runs
		QLabel         *lbTciStatus;       // listening / clients / error
		QComboBox      *cbTciAddr;         // bind address (editable)
		QSpinBox       *sbTciPort;
		QPushButton    *pbTciPortDef;
		QCheckBox      *chbTciEmuProto;    // protocol: ExpertSDR3 (else MicronSDR)
		QCheckBox      *chbTciEmuDev;      // device: SunSDR2PRO (else Micron-TRX)
		QCheckBox      *chbTciInitState;   // the full state on connect
		QSpinBox       *sbTciRate;         // ms between the state updates sent
		QComboBox      *cbTciTxCh;         // TX audio from the client: L+R, L, R
		QCheckBox      *chbTciCwAuto;      // "CW" from a client: CWL below 10 MHz, CWU above
		QCheckBox      *chbTciCwOut;       // CWL / CWU sent as "CW"
		QCheckBox      *chbTciSwapIq;
		QCheckBox      *chbTciIq96;        // IQ stream at 96 kHz (the 48 kHz IQ interpolated)
		QCheckBox      *chbTciLog;         // the commands into the log box
		QPlainTextEdit *pteTciLog;
		QPushButton    *pbTciLogClear;
		// Spots page (after Remote): the spots of the network on the panorama (SpotNet; the main
		// window loads and saves them, Options.ini group Spots)
		QWidget        *pageSpots;
		QCheckBox      *chbSpCluster;      // the DX cluster connected
		QComboBox      *cbSpHost;          // its node (editable)
		QSpinBox       *sbSpPort;
		QLineEdit      *leSpLogin;         // the login call (empty: my call)
		QPlainTextEdit *pteSpCmds;         // sent after the login, one a line
		QPushButton    *pbSpConnect;       // the cluster settings applied (connected again)
		QLabel         *lbSpCluster;       // its state
		QCheckBox      *chbSpPota, *chbSpSota, *chbSpPsk;
		QLabel         *lbSpFeeds;         // the feeds: their spots, errors
		QCheckBox      *chbSpShow;         // drawn on the panorama
		QSpinBox       *sbSpMaxAge;        // min
		QComboBox      *cbSpSize;          // Small / Medium / Large
		QSpinBox       *sbSpLanes;
		QCheckBox      *chbSpSetMode;      // a click: the mode of the spot too
		QPushButton    *pbSpColor[4];      // DX, POTA, SOTA, PSK
		QPushButton    *pbSpColorDef;
		void buildSpotsPage();

		QString PathProg0;
		QString PathProg1;
		QString PathProg2;
		QString PathProg3;
		QString PathProg4;

		void StartProgs();
		void StopProgs();

		void SetProg0(bool IsStarted, QString Path);
		void SetProg1(bool IsStarted, QString Path);
		void SetProg2(bool IsStarted, QString Path);
		void SetProg3(bool IsStarted, QString Path);
		void SetProg4(bool IsStarted, QString Path);

		void GetPowerCorrection(BAND_MODE Band, float *pValDb);
		void SetPowerCorrection(BAND_MODE Band, float ValDb);

		int GetWindowType();

		float getSampleRate();
		void setSampleRate(uint value);

		void setWaveFilesDirLocation(QString path);
		QString getWaveFilesDirLocation();
		QString getWaveFilesDirLocationDefault();

    private:
        void SetupPluginList();

	private slots:
		void ChangePage(QListWidgetItem *current, QListWidgetItem *previous);

		void OnOK();
		void OnCancel();

		void OnTxGainChange(int Val);
		void OnTxPhaseChange(int Val);
        void OnTxGainChangeCw(int Val);
        void OnTxPhaseChangeCw(int Val);
        void OnTxGainChangeAmFm(int Val);
        void OnTxPhaseChangeAmFm(int Val);
		void OnProg0();
		void OnProg1();
		void OnProg2();
		void OnProg3();
		void OnProg4();
		void OnEnableExControl(int State);
		void LaunchProgs();
		void PowerCorrect160(int Val);
		void PowerCorrect80(int Val);
		void PowerCorrect60(int Val);
		void PowerCorrect40(int Val);
		void PowerCorrect30(int Val);
		void PowerCorrect20(int Val);
		void PowerCorrect17(int Val);
		void PowerCorrect15(int Val);
		void PowerCorrect12(int Val);
		void PowerCorrect10(int Val);
		void PowerCorrect6(int Val);
        void PowerCorrect2(int Val);
        void PowerCorrect07(int Val);
		void OnPttDsr(bool stat);
		void OnPttCts(bool stat);
		void OnKeyDsr(bool stat);
		void OnKeyCts(bool stat);
		void soundChanged(int val);
		void soundVacChanged(int val);
		void soundDrvChanged(int val);
		void soundVacDrvChanged(int val);
		void openWaveDir();
		void viewLocationLogFile();

	public slots:
		void OnGlitchCompChanged(int Val);
		void pttOpen(bool stat);
		void keyOpen(bool stat);
        void OnSdrType(int Type);
        void SetWindowType(int type);
        void onEnableXvtrx(bool stat);
        void onSdrTypeChanged(int index);

	signals:
		void SoundCardOptChanged();
		void driverChanged(int);
		void driverVacChanged(int);
		void RxMagRej(double);
		void RxPhaseRej(double);
		void TxMagRej(double);
		void TxPhaseRej(double);
        void TxMagRejCw(double);
        void TxPhaseRejCw(double);
        void TxMagRejAmFm(double);
        void TxPhaseRejAmFm(double);
		void PowerCorrectChanged160(int Val);
		void PowerCorrectChanged80(int Val);
		void PowerCorrectChanged60(int Val);
		void PowerCorrectChanged40(int Val);
		void PowerCorrectChanged30(int Val);
		void PowerCorrectChanged20(int Val);
		void PowerCorrectChanged17(int Val);
		void PowerCorrectChanged15(int Val);
		void PowerCorrectChanged12(int Val);
		void PowerCorrectChanged10(int Val);
		void PowerCorrectChanged6(int Val);
        void PowerCorrectChanged2(int Val);
        void PowerCorrectChanged07(int Val);
		void GlitchCompChanged(QByteArray);
        void PttChanged(bool);
        void KeyChanged(bool);
        void DashChanged(bool);
        void DotChanged(bool);
        void XvtrxEnable(bool);
		void wavePathChanged(QString path);
        void SdrPluginChanged(QString);

};

#endif // OPTIONS_H
