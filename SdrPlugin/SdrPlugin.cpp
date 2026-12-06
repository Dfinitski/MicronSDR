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

#include "SdrPlugin.h"
#include "../DriverSetup.h"
#include <cmath>

// Hardware layer of the program.
// The "Audio" page of the options (former SoundCard Options) is the PC audio:
// demodulated sound to the speakers, microphone input for transmit.
// Former ExtIO/plugin control is replaced by the Micron-TRX USB transceiver (MicronTrx).
// The sound card (PortAudio) is still used for audio output; on receive its input
// is replaced by RX0 IQ samples from the device (see DspCallBack and readRxIq).

static const int MICRON_RX_RATE = 48000;     // RX0 rate used for now

SdrPlugin::SdrPlugin(Options *pOpt, StreamCallback *pCallBack, StreamCallback *pCallBack4, void *UsrData, QWidget *parent) : QWidget(parent)
{
    CalibrateFreq = 1.0;
    FreqDDS = 1800000;
    rxOffset = 0;
    rx2Offset = 0;
    lastBs0Frame = 0;
    viewRate = 3;
    viewCenter = 1800000;
    isStarted = false;
    pUi = &pOpt->ui;
    pOptions = pOpt;
    AudioCallBack = pCallBack;
    AudioCallBack4 = pCallBack4;
    SdrType = SUNSDR;
    pAudio = new pa19(UsrData);
    // PC audio = speakers only for now. Full duplex on two different devices fails with
    // WDM-KS, WASAPI and DirectSound; the microphone will be a separate stream (TX).
    pAudio->setOutputOnly(true);
    pTrx = new MicronTrx(this);
    pAudio->open();
    pUi->cbPaDriver->addItems(pAudio->driverName());
    pUi->cbPaIn->addItems(pAudio->inDevName(0));
    pUi->cbPaOut->addItems(pAudio->outDevName(0));
    connect(pOpt, SIGNAL(driverChanged(int)), this, SLOT(onPaDriverChanged(int)));
    connect(pUi->tbSDR, SIGNAL(currentChanged(int)), this, SLOT(onSdrTypeChanged(int)));
    connect(pTrx, SIGNAL(deviceInfo(QString)), this, SIGNAL(sunsdrConnectInfo(QString)), Qt::QueuedConnection);
    connect(pTrx, SIGNAL(devicePttChanged(bool)), this, SIGNAL(devicePttChanged(bool)), Qt::QueuedConnection);
    connect(pTrx, SIGNAL(linkState(bool,QString)), this, SIGNAL(linkState(bool,QString)), Qt::QueuedConnection);

    Sun2CalibrateFreq = 1.0;
}

SdrPlugin::~SdrPlugin()
{
    pAudio->stop();
    pTrx->close();
    delete pTrx;
    delete pAudio;
}

void SdrPlugin::onPaDriverChanged(int Index)
{
	pUi->cbPaIn->clear();
	pUi->cbPaIn->addItems(pAudio->inDevName(Index));
	pUi->cbPaOut->clear();
	pUi->cbPaOut->addItems(pAudio->outDevName(Index));
}

void SdrPlugin::onSdrTypeChanged(int Index)
{
	SdrType = (SDR_DEVICE)Index;
}

// Plugins are not used any more. The slots are kept because the main window calls them.
void SdrPlugin::onSdrPluginChanged(QString)
{
}

void SdrPlugin::onSdrShowConfig()
{
}

void SdrPlugin::OnModeChanged(int)
{
}

void SdrPlugin::OnTuneChanged(int)
{
}

void SdrPlugin::SoundCardSampleRateChanged(int)
{
}

void SdrPlugin::onS2ChangeBuffers(int)
{
}

void SdrPlugin::SetSdrType(SDR_DEVICE Type)
{
	SdrType = Type;
}

// ATT button (index of the menu: 0 = -30 dB, 1 = -20, 2 = -10, 3 = 0, 4 = +10): attenuator and
// LNA together - UCP 34 = |dB| (30, 20, 10, 0), +10 dB: UCP 34 = 0 and UCP 36 (LNA) = 1;
// UCP 36 = 0 for all other values
void SdrPlugin::SetPreamp(int Preamp)
{
    static const int attDb[5] = { 30, 20, 10, 0, 0 };
    int i = qBound(0, Preamp, 4);
    pTrx->setAttLna(attDb[i], i == 4);
}

void SdrPlugin::SetExtCtrl(DWORD)
{
}

// Two frequencies: the panorama centre (DDS of the program) -> BS0,
// the receiver = centre + offset -> RX0. The receiver slides over the panorama.
void SdrPlugin::SetDdsFreq(double Freq)
{
	FreqDDS = Freq*cal();
    updateFrequencies();
}

void SdrPlugin::setRxTuning(double ddsHz, double offsetHz)
{
    FreqDDS = ddsHz*cal();
    rxOffset = offsetHz;
    updateFrequencies();
}

void SdrPlugin::SetRx1Osc(double Freq)
{
    rxOffset = -Freq;
    updateFrequencies();
}

void SdrPlugin::SetRx2Osc(double Freq)
{
    rx2Offset = -Freq;
    updateFrequencies();
}

void SdrPlugin::updateFrequencies()
{
    // RX0 = receiver; the band scope centre is set by the panorama view (setPanoramaView)
    // every frequency in the one UCP that goes out now: the TX frequency (in CW the device keys
    // on it by itself, from its paddle input) and RX1 first, quietly; setFrequencies sends
    qint64 rx0 = qRound64(FreqDDS + rxOffset * cal());
    const qint64 tf = txFreqFn ? txFreqFn() : 0;
    if(tf > 0)
        pTrx->setTxFreq(qRound64(tf * cal()), false);
    // RX1 = second receiver, same reference
    pTrx->setRx1Freq(qRound64(FreqDDS + rx2Offset * cal()), false);
    pTrx->setFrequencies(rx0, viewCenter);
}

// Band scope for the window on the screen. There are 4096 bins and about 2000 screen
// pixels, so there is a reserve of ~2 in resolution: the narrowest rate is used for which the
// window takes 44..92 % of the band scope. On the screen there are then always ~0.8..1.7
// bins per pixel - the same resolution at every zoom. Hysteresis: up above 92 %, down
// below 44 % (after a step down the window takes 88 %). The centre follows the window and
// is moved when the window comes close to the edge of the band scope.
void SdrPlugin::setPanoramaView(double centerHz, double spanHz, int pixels)
{
    const double UP = 0.92, DOWN = 0.44;
    // the remote mode: the server cuts this window out of the band scope (only changes go out)
    if(pixels > 0)
        pTrx->setRemoteView(centerHz * cal(), spanHz * cal(), pixels);
    if(!pTrx->hasTx())
    {
        // SDR-Micron: no band scope, the frames come from the RX0 IQ (192 kHz around the receiver)
        viewRate = 2;
        return;
    }
    int rate = viewRate;
    while(rate < MicronTrx::BS0_RATES - 1 && spanHz > UP * MicronTrx::bs0SpanHz(rate))
        rate++;
    while(rate > 0 && spanHz < DOWN * MicronTrx::bs0SpanHz(rate))
        rate--;

    double margin = (MicronTrx::bs0SpanHz(rate) - spanHz) / 2.0;     // free band on each side
    bool recenter = rate != viewRate || fabs(centerHz * cal() - (double)viewCenter) > margin * 0.5;
    if(recenter)
        viewCenter = qRound64(centerHz * cal());
    // A negative centre is fine: the device runs at |centre| and the frame is mirrored
    // (MicronTrx), with the same resolution as anywhere else
    viewRate = rate;
    pTrx->setBs0(viewCenter, viewRate);
}

// A band button recalls the band scope it had: rate and centre (the view logic keeps them while
// they still cover the window)
void SdrPlugin::setPanoramaState(qint64 centerHz, int rate)
{
    if(rate < 0 || rate >= MicronTrx::BS0_RATES)
        return;
    viewRate = rate;
    viewCenter = centerHz;
    pTrx->setBs0(viewCenter, viewRate);
}

float SdrPlugin::GetDdsFreq()
{
	return FreqDDS/cal();
}

void SdrPlugin::SetTrxMode(bool Tx)
{
    // the program transmits / receives: TX0 data on/off (PTT itself: setPcPtt)
    pTrx->setTxActive(Tx);
}

void SdrPlugin::Close()
{
    pAudio->stop();
    pTrx->close();
	pAudio->close();
}

int SdrPlugin::Start()
{
	if(isStarted)
		return -4;

	OptPlug.cbPaDriverIndex = pUi->cbPaDriver->currentIndex();
	OptPlug.cbPaOutIndex = pUi->cbPaOut->currentIndex();
	OptPlug.cbPaInIndex = pUi->cbPaIn->currentIndex();
	OptPlug.cbPaChannelsIndex = 0;     // stereo audio; 4 channels were for IQ via the sound card
	OptPlug.cbPaSampleRate = MICRON_RX_RATE;   // the DSP rate; pa19 opens the speakers at 48 or 44.1 kHz
	OptPlug.cbPaBufferSizeIndex = pUi->cbPaBufferSize->currentIndex();
	OptPlug.sbPaLattency = pUi->sbPaLattency->value();
	OptPlug.sbDdsMul = pUi->cbDdsOsc->currentIndex()+1;

    QString info;
    // the device of Options -> SDR: 0 Micron-TRX (transceiver), 1 SDR-Micron (receiver)
    // (the remote mode: the transceiver of the server)
    pTrx->setModel(pTrx->remoteWanted() ? MicronTrx::TRX : (pUi->cbSdrType->currentIndex() == 1 ? MicronTrx::RX : MicronTrx::TRX));
    if(!pTrx->open(&info))
    {
        // v326: no USB driver (no ftd2xx, or the device plugged in with no driver): the program
        // offers to install it (DriverSetup)
        if(!pTrx->remoteWanted() && (pTrx->driverMissing() || DriverSetup::ftdiWithoutDriver()))
            DriverSetup::offer(0, info);
        else
            QMessageBox::warning(0, pTrx->remoteWanted() ? "Micron remote" : "Micron-TRX", info);
        emit sunsdrConnectInfo("SDR device is not connected.");
        return -1;
    }
    updateFrequencies();

	pAudio->setParam(&OptPlug);
	pAudio->setExclusive(pOptions->chbWasapiExclusive->isChecked());
    int err;
	if(OptPlug.cbPaChannelsIndex == 0)
        err = pAudio->start(AudioCallBack);
	else
        err = pAudio->start(AudioCallBack4);
    if(err != 0)
    {
        pTrx->pause();
        return -1;
    }

	isStarted = true;      // audio settings stay editable: a change restarts the stream
    emit sunsdrConnectInfo("Device:   " + info);
	return 0;
}

// The sound card settings changed (Options): the audio stream alone is stopped and started with
// the new settings; the device (USB, RX0/RX1/BS0, TX) is not touched
void SdrPlugin::stopAudio()
{
	if(isStarted)
		pAudio->stop();
}

int SdrPlugin::startAudio()
{
	if(!isStarted)
		return -1;
	OptPlug.cbPaDriverIndex = pUi->cbPaDriver->currentIndex();
	OptPlug.cbPaOutIndex = pUi->cbPaOut->currentIndex();
	OptPlug.cbPaInIndex = pUi->cbPaIn->currentIndex();
	OptPlug.cbPaChannelsIndex = 0;     // stereo audio; 4 channels were for IQ via the sound card
	OptPlug.cbPaSampleRate = MICRON_RX_RATE;   // the DSP rate; pa19 opens the speakers at 48 or 44.1 kHz
	OptPlug.cbPaBufferSizeIndex = pUi->cbPaBufferSize->currentIndex();
	OptPlug.sbPaLattency = pUi->sbPaLattency->value();
	OptPlug.sbDdsMul = pUi->cbDdsOsc->currentIndex()+1;
	pAudio->setParam(&OptPlug);
	pAudio->setExclusive(pOptions->chbWasapiExclusive->isChecked());
	int err = pAudio->start(AudioCallBack);
	if(err != 0)
		qWarning() << "SdrPlugin: startAudio(): the audio stream did not start, error" << err;
	return err;
}

void SdrPlugin::Stop()
{
	pAudio->stop();
    pTrx->pause();          // keep the device open: restart (e.g. after an audio change) is fast
	isStarted = false;
}

bool SdrPlugin::IsStart()
{
	return isStarted;
}

void SdrPlugin::closeDevice()
{
    pTrx->close();
}

bool SdrPlugin::sendPacket(const QByteArray &p)
{
    return pTrx->sendPacket(p);
}

void SdrPlugin::SetDdsCalibrate(double val)
{
	CalibrateFreq = val;
}

// Not used with Micron-TRX
void SdrPlugin::setCalGen(bool)
{
}

void SdrPlugin::setVhfOsc(quint32)
{
}

void SdrPlugin::setUhfOsc(quint32)
{
}

void SdrPlugin::setMute(bool)
{
}

void SdrPlugin::setXvAnt(int)
{
}
