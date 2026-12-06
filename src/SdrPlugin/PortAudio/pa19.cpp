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

#include "pa19.h"
#include <cstring>
#include <cmath>
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#ifdef Q_OS_WIN
#include <windows.h>
#include <mmsystem.h>                   // timeBeginPeriod / timeEndPeriod (winmm)
#endif

int Pa19CallBack(const void *input, void *output, unsigned long frameCount, const PaStreamCallbackTimeInfo* timeInfo, unsigned long statusFlags, void *userData)
{
	pa19 *pPa19 = (pa19*)userData;
	if(input == 0 && pPa19->resampling)
	{
		// the speakers run at 44.1 kHz: the DSP callback is called in 48 kHz blocks
		pPa19->resampledCallback((float **)output, frameCount);
		return 0;
	}
	if(input == 0)
	{
		// Output-only stream: the DSP callback gets writable input buffers with the microphone
		// (the separate input stream), or silence
		if((unsigned long)pPa19->silentL.size() < frameCount)
			frameCount = pPa19->silentL.size();     // never happens: the buffer size is fixed
		pPa19->readMic(pPa19->silentPtr[0], pPa19->silentPtr[1], frameCount);
		input = pPa19->silentPtr;
	}
	pPa19->pCallbackFunc(input, output, frameCount, pPa19->pUserData);
	return 0;
};

// Microphone input stream: the samples into the ring buffer (mono -> both channels)
int Pa19InCallBack(const void *input, void *, unsigned long frameCount, const PaStreamCallbackTimeInfo*, unsigned long, void *userData)
{
	pa19 *p = (pa19*)userData;
	if(input == 0 || frameCount == 0)
		return 0;
	const float * const *in = (const float * const *)input;
	const float *l = in[0];
	const float *r = (p->micChannels > 1) ? in[1] : in[0];
	const unsigned mask = pa19::MIC_RING - 1;
	unsigned w = p->micWr.load(std::memory_order_relaxed);
	float *rl = p->micRingL.data();
	float *rr = p->micRingR.data();
	for(unsigned long i = 0; i < frameCount; i++)
	{
		rl[(w + i) & mask] = l[i];
		rr[(w + i) & mask] = r[i];
	}
	p->micWr.store(w + (unsigned)frameCount, std::memory_order_release);
	return 0;
}

// The output callback takes n microphone frames. The ring keeps about two audio buffers. If the
// microphone and the speakers are different devices (different clocks), the fill drifts: too
// much -> the oldest samples are dropped, too little -> silence until it is filled again. With
// one device (one clock) neither happens.
void pa19::readMic(float *l, float *r, unsigned long n)
{
	if(pStreamIn == 0 || micRingL.isEmpty())
	{
		memset(l, 0, n * sizeof(float));
		memset(r, 0, n * sizeof(float));
		return;
	}
	const unsigned mask = MIC_RING - 1;
	// target fill at least 50 ms: the microphone driver delivers in bursts of its own size (not
	// the audio buffer size); a small target made the fill run out between bursts (silence) and
	// overflow at a burst (samples dropped) - the sound broke up
	const unsigned target = (unsigned)qMax<unsigned long>(qMax<unsigned long>(2 * (unsigned long)bufferSize, 2 * n),
	                                                      (unsigned long)(sampleRate * 0.05));
	unsigned wr = micWr.load(std::memory_order_acquire);
	unsigned rd = micRd.load(std::memory_order_relaxed);
	unsigned avail = wr - rd;
	micFill.store(avail, std::memory_order_relaxed);
	if(avail > 3 * target || avail > MIC_RING / 2)
	{
		rd = wr - target;               // the microphone clock is faster: drop the oldest
		avail = target;
		micDrops.fetch_add(1, std::memory_order_relaxed);
	}
	if(!micPrimed)
	{
		if(avail < target)
		{
			memset(l, 0, n * sizeof(float));
			memset(r, 0, n * sizeof(float));
			micRd.store(rd, std::memory_order_relaxed);
			return;
		}
		micPrimed = true;
	}
	unsigned long k = qMin<unsigned long>(n, avail);
	const float *rl = micRingL.constData();
	const float *rr = micRingR.constData();
	for(unsigned long i = 0; i < k; i++)
	{
		l[i] = rl[(rd + i) & mask];
		r[i] = rr[(rd + i) & mask];
	}
	if(k < n)
	{
		memset(l + k, 0, (n - k) * sizeof(float));
		memset(r + k, 0, (n - k) * sizeof(float));
		micPrimed = false;              // the microphone clock is slower: fill again
		micUnderruns.fetch_add(1, std::memory_order_relaxed);
	}
	micRd.store(rd + (unsigned)k, std::memory_order_relaxed);
}

void pa19::startMic(void *wasapiInfo)
{
	stopMic();
	if(inParam.device == paNoDevice)
		return;
	const PaDeviceInfo *info = Pa_GetDeviceInfo(inParam.device);
	if(!info || info->maxInputChannels < 1)
		return;
	micChannels = qMin(2, info->maxInputChannels);
	PaStreamParameters p = inParam;
	p.channelCount = micChannels;
	p.sampleFormat = paFloat32 | paNonInterleaved;
	const PaHostApiInfo *api = Pa_GetHostApiInfo(info->hostApi);
	bool isWasapi = api && api->type == paWASAPI;
	p.hostApiSpecificStreamInfo = isWasapi ? wasapiInfo : 0;
	micRingL.fill(0.0f, MIC_RING);
	micRingR.fill(0.0f, MIC_RING);
	micWr.store(0);
	micRd.store(0);
	micPrimed = false;
	micDrops.store(0);
	micUnderruns.store(0);
	micFill.store(0);
	PaError Err = Pa_OpenStream(&pStreamIn, &p, 0, sampleRate, bufferSize, 0, Pa19InCallBack, this);
	if(Err == paIncompatibleHostApiSpecificStreamInfo && isWasapi)
	{
		p.hostApiSpecificStreamInfo = 0;
		Err = Pa_OpenStream(&pStreamIn, &p, 0, sampleRate, bufferSize, 0, Pa19InCallBack, this);
	}
	if(Err == paNoError)
		Err = Pa_StartStream(pStreamIn);
	if(Err != paNoError)
	{
		QString t = QString("Can't start the microphone input (%1):\n%2\n\nInput: %3\nSample rate %4 Hz.\n\n"
		                    "Receive works; transmit has no modulation from the sound card.")
		            .arg(api ? QString::fromLocal8Bit(api->name) : QString("?"))
		            .arg(QString::fromLocal8Bit(Pa_GetErrorText(Err)))
		            .arg(QString::fromLocal8Bit(info->name))
		            .arg(sampleRate);
		if(isWasapi)
			t += "\n\nWASAPI shared mode: set the microphone format in Windows to 48000 Hz.";
		qWarning() << "pa19::startMic():" << t;
		QMessageBox::warning(0, "Audio", t);
		if(pStreamIn)
			Pa_CloseStream(pStreamIn);
		pStreamIn = 0;
		return;
	}
	qDebug() << "pa19: microphone" << info->name << micChannels << "ch";
}

void pa19::stopMic()
{
	if(pStreamIn)
	{
		PaStream *s = pStreamIn;
		pStreamIn = 0;                  // the output callback stops reading the ring
		Pa_AbortStream(s);
		Pa_CloseStream(s);
	}
}

pa19::pa19(void *UserData)
{
	IsOpened = false;
	isStarted = false;
	pCallbackFunc = 0;
	pUserData = UserData;
    pStream1 = 0;
    sampleRate = 48000;
    bufferSize = 1024;
    inParam.device = paNoDevice;
    outParam.device = paNoDevice;
    outputOnly = false;
    wantExclusive = false;
    exclActive = false;
    outLatency = 0.0;
    devRate = 48000;
    resampling = false;
    rsNum = rsDen = 1;
    rsLen = rsPos = rsFrac = fifoLen = 0;
    silentPtr[0] = silentPtr[1] = 0;
    pStreamIn = 0;
    micChannels = 2;
    micDrops.store(0);
    micUnderruns.store(0);
    micFill.store(0);
    micWr.store(0);
    micRd.store(0);
    micPrimed = false;
}
pa19::~pa19()
{

}
void pa19::open()
{
	if(!IsOpened)
	{
		IsOpened = true;
#ifdef Q_OS_WIN
		// 1 ms system timer while the program runs. The DirectSound / MME host APIs of PortAudio
		// are paced by Windows timers; at the default 15.6 ms resolution the stream starves and
		// the sound drops out - until another program (a browser playing video) sets 1 ms itself.
		timeBeginPeriod(1);
#endif
		Pa_Initialize();
	}
}
void pa19::close()
{
	if(IsOpened)
	{
		IsOpened = false;
		Pa_Terminate();
#ifdef Q_OS_WIN
		timeEndPeriod(1);
#endif
	}
}
int pa19::start(StreamCallback *Func)
{
	if(Func == 0)
    {
		qDebug()<< "pa19: start( " <<  Func << " )";
		return -1;
    }

	if(isStarted)
		return -2;

	errText.clear();
	if(outParam.device == paNoDevice)
		errText = "No audio output device selected.";
	else if(!outputOnly && inParam.device == paNoDevice)
		errText = "No audio input (microphone) device selected.";
	if(!errText.isEmpty())
	{
		qWarning() << "pa19::start():" << errText;
		QMessageBox::warning(0, "Audio", errText);
		return -1;
	}

	pCallbackFunc = Func;
	if(pStream1 != 0)
	{
		Pa_AbortStream(pStream1);
		Pa_CloseStream(pStream1);
		pStream1 = 0;
	}

	if(outputOnly)
	{
		silentL.fill(0.0f, bufferSize * 2);     // margin: some host APIs may pass more
		silentR.fill(0.0f, bufferSize * 2);
		silentPtr[0] = silentL.data();
		silentPtr[1] = silentR.data();
	}

	// WASAPI: PaWasapiStreamInfo of PortAudio v19.7 (same layout as in pa_win_wasapi.h).
	// Shared mode: let Windows convert the sample rate / format if the device mix format
	// differs (paWinWasapiAutoConvert). Exclusive mode (option): the Windows mixer is bypassed,
	// the stream thread runs as "Pro Audio" (paWinWasapiExclusive | paWinWasapiThreadPriority).
	enum { WASAPI_EXCLUSIVE = 1, WASAPI_THREAD_PRIORITY = 16, WASAPI_AUTO_CONVERT = 64,
	       WASAPI_PRIO_PRO_AUDIO = 6 };
	struct WasapiInfo
	{
		unsigned long size;
		PaHostApiTypeId hostApiType;
		unsigned long version;
		unsigned long flags;
		unsigned long channelMask;
		void *hostProcessorOutput;
		void *hostProcessorInput;
		int threadPriority;
		int streamCategory;
		int streamOption;
	} wasapi;
	memset(&wasapi, 0, sizeof(wasapi));
	wasapi.size = sizeof(wasapi);
	wasapi.hostApiType = paWASAPI;
	wasapi.version = 1;
	wasapi.flags = WASAPI_AUTO_CONVERT;
	const PaDeviceInfo *outInfo = Pa_GetDeviceInfo(outParam.device);
	const PaHostApiInfo *outApi = outInfo ? Pa_GetHostApiInfo(outInfo->hostApi) : 0;
	bool isWasapi = outApi && outApi->type == paWASAPI;
	apiName = outApi ? QString::fromLocal8Bit(outApi->name) : QString();
	exclActive = false;
	outLatency = 0.0;

	// The DSP runs at sampleRate (48 kHz). The speakers are opened at 48 kHz; a device that
	// cannot do it (e.g. 44.1 kHz only in exclusive mode) is opened at 44.1 kHz and the DSP
	// output is resampled (see resampledCallback). Order: exclusive 48 / 44.1 (if wanted),
	// then normal 48 / 44.1. 44.1 kHz only for the output-only stream (the mic is separate).
	const double rates[2] = { sampleRate, 44100.0 };
	const int nRates = (outputOnly && sampleRate != 44100.0) ? 2 : 1;
	auto openStart = [&](const PaStreamParameters *in, const PaStreamParameters *out, double rate) -> PaError
	{
		unsigned long frames = (unsigned long)qMax<qint64>(64, qRound64(bufferSize * rate / sampleRate));
		PaError e = Pa_OpenStream(&pStream1, in, out, rate, frames, 0, Pa19CallBack, this);
		if(e != paNoError)
		{
			pStream1 = 0;
			return e;
		}
		devRate = rate;
		resampling = (rate != sampleRate);
		if(resampling)
			initResampler();
		e = Pa_StartStream(pStream1);
		if(e != paNoError)
		{
			Pa_CloseStream(pStream1);
			pStream1 = 0;
			resampling = false;
		}
		return e;
	};

	PaError Err = paInternalError;
	if(isWasapi && wantExclusive && outputOnly)
	{
		WasapiInfo excl = wasapi;
		excl.flags = WASAPI_EXCLUSIVE | WASAPI_THREAD_PRIORITY;
		excl.threadPriority = WASAPI_PRIO_PRO_AUDIO;
		PaStreamParameters outExcl = outParam;
		outExcl.suggestedLatency = (double)bufferSize / sampleRate;   // one buffer
		outExcl.hostApiSpecificStreamInfo = &excl;
		for(int r = 0; r < nRates && !exclActive; r++)
		{
			Err = openStart(0, &outExcl, rates[r]);
			if(Err == paNoError)
				exclActive = true;
			else
				qWarning() << "pa19: WASAPI exclusive mode at" << rates[r] << "Hz refused:" << Pa_GetErrorText(Err);
		}
		if(!exclActive)
			qWarning() << "pa19: the shared mode is used";
	}
	if(!exclActive)
	{
		for(int r = 0; r < nRates; r++)
		{
			outParam.hostApiSpecificStreamInfo = isWasapi ? &wasapi : 0;
			inParam.hostApiSpecificStreamInfo = (isWasapi && !outputOnly) ? &wasapi : 0;
			Err = openStart(outputOnly ? 0 : &inParam, &outParam, rates[r]);
			if(Err == paIncompatibleHostApiSpecificStreamInfo && isWasapi)
			{
				qWarning() << "pa19: WASAPI auto-convert is not accepted, opening without it";
				outParam.hostApiSpecificStreamInfo = 0;
				inParam.hostApiSpecificStreamInfo = 0;
				Err = openStart(outputOnly ? 0 : &inParam, &outParam, rates[r]);
			}
			if(Err == paNoError)
				break;
			qWarning() << "pa19: output at" << rates[r] << "Hz failed:" << Pa_GetErrorText(Err);
		}
	}
	outParam.hostApiSpecificStreamInfo = 0;     // points to a local variable
	inParam.hostApiSpecificStreamInfo = 0;
	if(Err != paNoError)
	{
		const PaHostApiInfo *api = Pa_GetHostApiInfo(Pa_GetDeviceInfo(outParam.device)->hostApi);
		errText = QString("Can't start the audio stream (%1):\n%2\n\n"
		                  "Output: %3\nInput: %4\nSample rate %5 Hz, buffer %6, latency %7 ms.")
		          .arg(api ? QString::fromLocal8Bit(api->name) : QString("?"))
		          .arg(QString::fromLocal8Bit(Pa_GetErrorText(Err)))
		          .arg(QString::fromLocal8Bit(Pa_GetDeviceInfo(outParam.device)->name))
		          .arg(outputOnly ? QString("(not used)") : QString::fromLocal8Bit(Pa_GetDeviceInfo(inParam.device)->name))
		          .arg(sampleRate).arg(bufferSize).arg(qRound(outParam.suggestedLatency * 1000));
		errText += "\n\nTried 48000 Hz and 44100 Hz.";
		qWarning() << "pa19::start():" << errText;
		QMessageBox::warning(0, "Audio", errText);
		if(pStream1)
		{
			Pa_CloseStream(pStream1);
			pStream1 = 0;
		}
		return -1;
	}
	isStarted = true;
	{
		const PaStreamInfo *si = Pa_GetStreamInfo(pStream1);
		outLatency = si ? si->outputLatency : 0.0;
	}
	qDebug() << "pa19: audio stream started:" << apiName << (exclActive ? "exclusive" : "shared/normal")
	         << devRate << "Hz" << (resampling ? "(DSP 48 kHz resampled)" : "")
	         << "buffer" << bufferSize << "output latency" << qRound(outLatency * 1000) << "ms";
	if(outputOnly)
		startMic(&wasapi);              // the microphone: a separate input stream (shared mode)
	return 0;
}
// ---------------------------------------------------------------------------
// 44.1 kHz speakers: DSP rate -> device rate
// ---------------------------------------------------------------------------
static int gcdInt(int a, int b) { while(b) { int t = a % b; a = b; b = t; } return a; }

static double besselI0(double x)
{
	double s = 1.0, t = 1.0;
	for(int k = 1; k < 50; k++)
	{
		t *= (x / (2.0 * k)) * (x / (2.0 * k));
		s += t;
		if(t < 1e-12 * s)
			break;
	}
	return s;
}

void pa19::initResampler()
{
	const int in = qRound(sampleRate), out = qRound(devRate);
	const int g = gcdInt(in, out);
	rsNum = in / g;                     // 160
	rsDen = out / g;                    // 147
	// low-pass at 20 kHz (below 22.05 kHz), Kaiser window, unity gain in every phase
	const double fc = 20000.0 / sampleRate;
	const double beta = 8.0;
	const int half = RS_TAPS / 2 - 1;   // taps before the current sample
	rsCoef.resize(rsDen * RS_TAPS);
	for(int p = 0; p < rsDen; p++)
	{
		double sum = 0.0;
		for(int k = 0; k < RS_TAPS; k++)
		{
			double x = (k - half) - (double)p / rsDen;      // distance from the wanted point
			double sinc = (fabs(x) < 1e-12) ? 1.0 : sin(M_PI * 2.0 * fc * x) / (M_PI * 2.0 * fc * x);
			double w = x / (RS_TAPS / 2.0);
			double win = (fabs(w) < 1.0) ? besselI0(beta * sqrt(1.0 - w * w)) / besselI0(beta) : 0.0;
			double h = 2.0 * fc * sinc * win;
			rsCoef[p * RS_TAPS + k] = (float)h;
			sum += h;
		}
		for(int k = 0; k < RS_TAPS; k++)
			rsCoef[p * RS_TAPS + k] = (float)(rsCoef[p * RS_TAPS + k] / sum);
	}
	const int cap = 2 * bufferSize + 2 * RS_TAPS;
	rsInL.fill(0.0f, cap);
	rsInR.fill(0.0f, cap);
	rsLen = half;                       // zero history
	rsPos = half;
	rsFrac = 0;
	fifoL.fill(0.0f, 4 * bufferSize + 64);
	fifoR.fill(0.0f, 4 * bufferSize + 64);
	fifoLen = 0;
	blkInL.fill(0.0f, bufferSize);
	blkInR.fill(0.0f, bufferSize);
	blkOutL.fill(0.0f, bufferSize);
	blkOutR.fill(0.0f, bufferSize);
}

void pa19::resampledCallback(float **out, unsigned long n)
{
	const int half = RS_TAPS / 2 - 1;
	while((unsigned long)fifoLen < n)
	{
		// one DSP block at 48 kHz: microphone in, the program's callback, speakers out
		const int m = bufferSize;
		readMic(blkInL.data(), blkInR.data(), m);
		float *inP[2] = { blkInL.data(), blkInR.data() };
		float *outP[2] = { blkOutL.data(), blkOutR.data() };
		pCallbackFunc(inP, outP, m, pUserData);
		if(rsLen + m > rsInL.size())
			break;                                      // never: the buffer holds 2 blocks
		memcpy(rsInL.data() + rsLen, blkOutL.constData(), m * sizeof(float));
		memcpy(rsInR.data() + rsLen, blkOutR.constData(), m * sizeof(float));
		rsLen += m;
		// interpolate every output sample whose taps are all here
		while(rsPos + RS_TAPS / 2 < rsLen && fifoLen < fifoL.size())
		{
			const float *c = rsCoef.constData() + rsFrac * RS_TAPS;
			const float *xl = rsInL.constData() + rsPos - half;
			const float *xr = rsInR.constData() + rsPos - half;
			float al = 0.0f, ar = 0.0f;
			for(int k = 0; k < RS_TAPS; k++)
			{
				al += c[k] * xl[k];
				ar += c[k] * xr[k];
			}
			fifoL[fifoLen] = al;
			fifoR[fifoLen] = ar;
			fifoLen++;
			rsFrac += rsNum;
			while(rsFrac >= rsDen)
			{
				rsFrac -= rsDen;
				rsPos++;
			}
		}
		// keep only the history the next outputs need
		int drop = rsPos - half;
		if(drop > 0)
		{
			memmove(rsInL.data(), rsInL.constData() + drop, (rsLen - drop) * sizeof(float));
			memmove(rsInR.data(), rsInR.constData() + drop, (rsLen - drop) * sizeof(float));
			rsLen -= drop;
			rsPos -= drop;
		}
	}
	unsigned long k = qMin<unsigned long>(n, (unsigned long)fifoLen);
	memcpy(out[0], fifoL.constData(), k * sizeof(float));
	memcpy(out[1], fifoR.constData(), k * sizeof(float));
	if(k < n)
	{
		memset(out[0] + k, 0, (n - k) * sizeof(float));
		memset(out[1] + k, 0, (n - k) * sizeof(float));
	}
	fifoLen -= (int)k;
	memmove(fifoL.data(), fifoL.constData() + k, fifoLen * sizeof(float));
	memmove(fifoR.data(), fifoR.constData() + k, fifoLen * sizeof(float));
}

void pa19::stop()
{
	stopMic();
	if(isStarted)
	{
		isStarted = false;
		Pa_AbortStream(pStream1);
		Pa_CloseStream(pStream1);

        pStream1 = 0;
	}
}
bool pa19::isStart()
{
	return isStarted;
}
void pa19::setParam(PLUGIN_OPTIONS *Param)
{
	outParam.device = (Param->cbPaOutIndex >= 0 && Param->cbPaOutIndex < outMap.size()) ? outMap[Param->cbPaOutIndex] : paNoDevice;
	outParam.channelCount = (Param->cbPaChannelsIndex + 1)*2;
	outParam.sampleFormat = paFloat32 | paNonInterleaved;
	outParam.suggestedLatency = Param->sbPaLattency/1000.0;
	outParam.hostApiSpecificStreamInfo = 0;

	inParam.device = (Param->cbPaInIndex >= 0 && Param->cbPaInIndex < inMap.size()) ? inMap[Param->cbPaInIndex] : paNoDevice;
	inParam.channelCount = (Param->cbPaChannelsIndex + 1)*2;
	inParam.sampleFormat = paFloat32 | paNonInterleaved;
	inParam.suggestedLatency = Param->sbPaLattency/1000.0;
	inParam.hostApiSpecificStreamInfo = 0;

	sampleRate = (double)(Param->cbPaSampleRate);
	bufferSize = 0x100 << Param->cbPaBufferSizeIndex;
}
QString pa19::getVersion()
{
	return QString(Pa_GetVersionText());
}
// List of host APIs (drivers) that have devices. Must be called before outDevName()/inDevName().
QStringList pa19::driverName()
{
	QStringList lst;
	hostMap.clear();
	for(int i = 0; i < Pa_GetHostApiCount(); i++)
	{
		const PaHostApiInfo *pInfo = Pa_GetHostApiInfo(i);
		if(!pInfo || pInfo->deviceCount <= 0)
			continue;
		hostMap << i;
		lst << QString::fromLocal8Bit(pInfo->name);
	}
	return lst;
}
// Output devices of the driver with index Host in the driverName() list
QStringList pa19::outDevName(int Host)
{
	QStringList lst;
	outMap.clear();
	if(Host < 0 || Host >= hostMap.size())
		Host = 0;
	if(hostMap.isEmpty())
		return lst;

	const PaHostApiInfo *pInfo = Pa_GetHostApiInfo(hostMap[Host]);
	for(int i = 0; i < pInfo->deviceCount; i++)
	{
		int DeviceIndex = Pa_HostApiDeviceIndexToDeviceIndex(hostMap[Host], i);
		const PaDeviceInfo *pDevInfo = Pa_GetDeviceInfo(DeviceIndex);
		if(pDevInfo && pDevInfo->maxOutputChannels >= 2)
		{
			outMap << DeviceIndex;
			lst << QString::fromLocal8Bit(pDevInfo->name);
		}
	}
	return lst;
}
// Input devices of the driver with index Host in the driverName() list
QStringList pa19::inDevName(int Host)
{
	QStringList lst;
	inMap.clear();
	if(Host < 0 || Host >= hostMap.size())
		Host = 0;
	if(hostMap.isEmpty())
		return lst;

	const PaHostApiInfo *pInfo = Pa_GetHostApiInfo(hostMap[Host]);
	for(int i = 0; i < pInfo->deviceCount; i++)
	{
		int DeviceIndex = Pa_HostApiDeviceIndexToDeviceIndex(hostMap[Host], i);
		const PaDeviceInfo *pDevInfo = Pa_GetDeviceInfo(DeviceIndex);
		if(pDevInfo && pDevInfo->maxInputChannels >= 1)		// mono microphones too
		{
			inMap << DeviceIndex;
			lst << QString::fromLocal8Bit(pDevInfo->name);
		}
	}
	return lst;
}
