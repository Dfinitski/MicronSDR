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

#ifndef PA19_H_
#define PA19_H_

#include <QtGlobal>

#include <QtWidgets>

#include <atomic>
#include <portaudio.h>      // Windows: portaudio_win/portaudio.h, Linux: system header
#include "../../Defines.h"

typedef void StreamCallback(const void *, void *, unsigned long, void *);

class pa19
{

	public:

		pa19(void *UserData);
		~pa19();

		StreamCallback *pCallbackFunc;
		void *pUserData;

		void open();
		void close();

		int start(StreamCallback *Func);
		void stop();
		bool isStart();
		void setParam(PLUGIN_OPTIONS *Param);

		QString getVersion();
		QStringList driverName();
		QStringList outDevName(int Host);
		QStringList inDevName(int Host);

		QString lastError() const { return errText; }
		// Output only: the main stream has no input (full duplex on two different devices fails
		// with WDM-KS, WASAPI and DirectSound). The microphone (input device) is a separate input
		// stream; its samples go through a ring buffer into the input buffers of the callback
		// (silence when there is no microphone).
		void setOutputOnly(bool on) { outputOnly = on; }
		bool micRunning() const { return pStreamIn != 0; }

		// WASAPI exclusive mode for the output stream (speakers): the Windows mixer is bypassed,
		// the device buffer is the audio buffer size. Used at the next start(); if the device
		// refuses it, the stream is opened in shared mode (exclusiveActive() = false).
		void setExclusive(bool on) { wantExclusive = on; }
		bool exclusiveActive() const { return isStarted && exclActive; }
		// Output latency reported by PortAudio for the running stream (host buffers), ms
		double outputLatencyMs() const { return isStarted ? outLatency * 1000.0 : 0.0; }
		QString hostApiName() const { return isStarted ? apiName : QString(); }
		// Sample rate the speakers were opened at: the DSP rate (48 kHz) or 44.1 kHz (resampled)
		double deviceRate() const { return isStarted ? devRate : 0.0; }

	private:
		bool IsOpened, isStarted;
		// Index in the lists shown in the UI -> PortAudio index.
		// Host APIs without devices (e.g. ASIO without drivers) are not listed.
		QList<int> hostMap, outMap, inMap;
		QString errText;
		bool outputOnly;
		bool wantExclusive, exclActive;
		double outLatency;                  // s, Pa_GetStreamInfo()->outputLatency
		QString apiName;
		// 44.1 kHz output: the DSP callback runs in 48 kHz blocks, its output is resampled
		// (windowed-sinc polyphase, rsNum/rsDen = DSP rate / device rate = 160/147)
		double devRate;
		bool resampling;
		enum { RS_TAPS = 32 };
		int rsNum, rsDen;                   // input step per output sample = rsNum / rsDen
		QVector<float> rsCoef;              // rsDen phases x RS_TAPS
		QVector<float> rsInL, rsInR;        // DSP-rate samples: history + the new block
		int rsLen, rsPos, rsFrac;           // valid samples, current sample, fraction (1/rsDen)
		QVector<float> fifoL, fifoR;        // device-rate output not played yet
		int fifoLen;
		QVector<float> blkInL, blkInR, blkOutL, blkOutR;   // one DSP block (48 kHz)
		void initResampler();
		void resampledCallback(float **out, unsigned long n);
		QVector<float> silentL, silentR;    // input buffers for the output-only mode
		float *silentPtr[2];
		friend int Pa19CallBack(const void *, void *, unsigned long, const PaStreamCallbackTimeInfo *, unsigned long, void *);
		friend int Pa19InCallBack(const void *, void *, unsigned long, const PaStreamCallbackTimeInfo *, unsigned long, void *);
		// microphone stream and its ring buffer (one writer: the input stream, one reader: the
		// output stream callback)
		PaStream *pStreamIn;
		int micChannels;
		enum { MIC_RING = 32768 };          // frames, power of two
		QVector<float> micRingL, micRingR;
		std::atomic<unsigned> micWr, micRd;
		bool micPrimed;
	public:
		// microphone ring diagnostics: samples dropped (mic clock faster / burst), underruns
		// (silence inserted), the fill at the last read
		std::atomic<unsigned> micDrops, micUnderruns, micFill;
	private:
		void startMic(void *wasapiInfo);
		void stopMic();
		void readMic(float *l, float *r, unsigned long n);
		double sampleRate;
		int bufferSize;
		PaStreamParameters inParam, outParam;
		PaStream	*pStream1;
};

#endif /* PA19_H_ */
