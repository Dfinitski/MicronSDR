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

#include "Panarama.h"
#include "HeapCheck.h"
#include "WfColorMaps.h"
#include "BandPlan.h"
#include "Theme.h"
#include <cmath>
#include <algorithm>
#include <QToolTip>
#include <QWindow>

// Receivers and the panorama centre: -35 .. 35 MHz. Below 0 the device works at |f| and the
// result is mirrored (MicronTrx): negative frequencies show the mirror image.
static const int PAN_FREQ_MAX = 35000000;

// Monotonic time, ms: the same clock as MicronTrx::monoMs (frame arrival times)
static qint64 paceNowMs() { QElapsedTimer t; t.start(); return t.msecsSinceReference(); }
// smooth (sub-line) waterfall scrolling: off - whole-line steps (see initializeGL)
static const bool WF_SMOOTH_SCROLL = false;

// Waterfall colour range from the noise (device frames, auto levels): black point this much
// below the noise level of the visible part, top this much above the black point. The noise
// then takes ~10-20 % of the palette (its dark start) and only signals are bright.
// "Offset min" / "Offset max" of the waterfall levels move the black point / the top.

// Zoom of the panorama: 1 .. ZOOM_MAX (1536 kHz .. 6 kHz on the screen)
static const double ZOOM_MAX = 256.0;
static const qint16 WF_RAW_EMPTY = -32768;		// a waterfall line not written yet
static const double ZOOM_DRAG_K = 2.7726;		// ln(256) / 2: whole width = x256
static const qint64 DEV_CACHE_MAX_AGE_MS = 5000;	// older cached frames are not used for the edges
// Device frames are in the FPGA scale (noise floor at the place of a 48 kHz band scope).
// Shown + 9 dB = as with the 384 kHz band scope, for which the levels of the waterfall and
// of the scale were set; the dB labels get 3 * rate - 9, so they stay true dBFS.
static const float  DEV_DISPLAY_REF_DB = 9.0f;
// Waterfall line of device frames: WF_DATA texels for a frequency range ~1.7 x the screen
// (screen resolution; real data where the frame has them, synthetic noise elsewhere) and a
// strip of WF_STRIP texels of synthetic noise, repeated to fill the screen after a zoom-out
static const int    WF_STRIP = 256;
static const int    WF_DATA  = 4096 - WF_STRIP;
// Zooming in moves the point under the cursor to the centre: it is there after this factor
static const double ZOOM_ANCHOR_FACTOR = 2.0;
#include <QtGlobal>
#include "WfRhi.h"
// the panorama is drawn with rgl::Context (its explicit API, on QRhi): no gl* calls
#include "rgl.h"

// the mouse position (Qt 6: position() / globalPosition(); x(), y(), globalPos() are
// deprecated there), whole pixels as before
static inline int evX(const QMouseEvent *e)
{
	return qRound(e->position().x());
}
static inline int evY(const QMouseEvent *e)
{
	return qRound(e->position().y());
}
static inline QPoint evGlobalPos(const QMouseEvent *e)
{
	return e->globalPosition().toPoint();
}

int pancompare(const void * a, const void * b)
{
  return ( *(float*)a - *(float*)b);
}

static float MemTmp = 0;

Panarama::Panarama(QWidget *pOpt, QWidget *parent)
	: RglWidget(parent)
{
	setMouseTracking(true);

	pPanOpt = new PanoramOpt(pOpt);
	pPanOpt->show();

	info_font = NULL;
	bandplan_font = NULL;
	dbm_font = NULL;
	band_font = NULL;
	cursor_font = NULL;
	rule_font = NULL;
	last_update = 0;
	waterfall_mode = 1;
	fps = 30;
	Vis = 0.01f;
	Cursor = CROSS;
	Mode = AM;
	TRxModeOld = RX;
	TRxMode = RX;
	isUpdate = false;
	TrxCnt = 1000;

	currentBand = 13;
	DbmTxState.offset = -120;
	DbmTxState.scale = 100;
	for(int i = 0; i < NUM_BANDS+1; i++)
	{
		DbmRxState[i].offset = -120;
		DbmRxState[i].scale  =  100;
	}

	IsXvrt = false;
	IsFilter2 = false;
	IsCrossF1 = false;
	CntBegin = 0;
	sPosZoomPan = 0.0;
	dPosZoomPan = 0.0;
	IsMoveGrid = true;
	IsDamping = true;
	StepMoveGrid = 0.0;
	StepDamping = 0.96;
	IsMoveUpdate = false;
	LockGrid = false;
	LockScreen = false;
	LockBand = false;
	IsChangedFilter = false;
	LockFilter = false;
	IsEnableSp = true;
	IsStart = false;
	MeanVal = 2;
	minDbm = 0;
	maxDbm = 100;
	CntUpdateBuff = 0;
	IsPeriodGetMax = false;
	CalibrateLevel = 0;
	CntMeaneBuff = 0;
	LineSpeedMax = 100;
	rotationX = 0;
	rotationY = 0;
	rotationZ = 0;
	HeighRule = RULE_HEIGH*2.0/height();
	IsWindow = false;
	CntLineSpeed = 0;
	IsChangedDbmLevel = false;
	NumLineTextures = 0;
	CntLinesTexture = 0;
	PresPosX = 0.0;
	PresPosY = 0.0;
	MovePosX = 0.0;
	MovePosY = 0.0;
	PresPosX2 = 0.0;
	PresPosY2 = 0.0;
	MovePosX2 = 0.0;
	MovePosY2 = 0.0;
	ScaleWindowX = 1.0;
	ScaleWindowY = 1.0;
	oy1 = ScaleWindowY;
	oy2_5 = 2.5*ScaleWindowY;
	oy5 = 5*ScaleWindowY;
	oy10 = 10*ScaleWindowY;
	oy20 = 20*ScaleWindowY;
	oy30 = 30*ScaleWindowY;
	ox1 = ScaleWindowX;
	ox2_5 = 2.5*ScaleWindowX;
	ox5 = 5*ScaleWindowX;
	ox10 = 10*ScaleWindowX;
	ox20 = 20*ScaleWindowX;
	ox30 = 30*ScaleWindowX;
	sRuleYPos = 0.0;
	dRuleYPos = 0.0;
	sScaleRuleX = 1.0;
	dScaleRuleX = 0.0;
	numStepGridDDS = 0;
	numStepGridFilter = 0;
	sFreqDDS = dFreqDDS = 0;
	sFreqFilter1 = dFreqFilter1 = 0;
	SampleRate = 48000;
	sDDSFreq = 0.0;
	dDDSFreq = 0.0;
	sFilter = 0.0;
	dFilter = 0.0;
	sRit = 0.0f;
	dRit = 0.0f;
	sFilter2 = 0.0;
	dFilter2 = 0.0;
	sPich = 100*2.0/SampleRate;
	dPich = 0;
	sPich2 = 0.0;
	dPich2 = 0.0;
	pitchVal2 = 0;
	Mode2 = LSB;
	rxFocus = 0;
	txViewSaved = false;
	rxSnap.valid = false;
	rxHold = false;
	txAvgValid = false;
	txAvgCenter = txAvgSpan = 0.0;
	txAvgMs = 0;
	txPeakN = 0;
	devPeak.valid = false;
	txDupFix = false;
	zoomerDragX = 0.0;
	zoomerBaseDds = 0;
	txSaveDds = 0;
	txSaveZoom = 1.0;
	txSavePos = 0.0;
	txFix = false;
	txZoomMin = 1.0;
	txSaveOffDb = -120.0;
	txSaveLenDb = 100.0;
	sRitValue = 0;
	dRitValue = 0;
	signalRitValue = 0;
	isOutOfRit = false;
	sBandPassLow = -5e3*2.0/SampleRate;
	dBandPassLow =  0.0;
	sBandPassHigh = 5e3*2.0/SampleRate;
	dBandPassHigh = 0.0;
	sBandPassLow2 = -5e3*2.0/SampleRate;
	dBandPassLow2 =  0.0;
	sBandPassHigh2 = 5e3*2.0/SampleRate;
	dBandPassHigh2 = 0.0;
	BandTxLow = -5000;
	BandTxHigh = 5000;
	ColorFilter2 = QColor(72, 176, 220, 255);
	BandLow = (sBandPassLow + dBandPassLow)*SampleRate/2.0;
	BandHigh = (sBandPassHigh + dBandPassHigh)*SampleRate/2.0;
	BandLow2 = (sBandPassLow + dBandPassLow)*SampleRate/2.0;
	BandHigh2 = (sBandPassHigh + dBandPassHigh)*SampleRate/2.0;
	LimitMinLowBand = -20000*2.0/SampleRate;
	LimitMaxHighBand = 20000*2.0/SampleRate;
	pRulePixmap = new QPixmap(":images/rule.png");
	// background pictures found by PanoramOpt in <exe>/Resources; very large ones are
	// reduced to 4096 px so that any video card can take them as a texture
	for(int i = 0; i < pPanOpt->bgFiles.size(); i++)
	{
		QImage img(pPanOpt->bgFiles[i]);
		if(!img.isNull() && (img.width() > 4096 || img.height() > 4096))
			img = img.scaled(4096, 4096, Qt::KeepAspectRatio, Qt::SmoothTransformation);
		bgImage.append(img);
		bgTexture.append(0);
	}
	pLeftRange = new QPixmap(":images/Panorama/agt_back-3.png");
	pRightRange = new QPixmap(":images/Panorama/agt_forward-5.png");
	BackgroundType = GRADIENT;		// v328: until the settings are read (was IMAGE)
	GridScaleType = kHz50;
	ScaleXPanoram = 1.0;
	TrxCnt = TX_TO_RX_TIME;
	CircleCnt = 0;
	MeanBuff = 5;
	stepDb = 10;
	meanSetting = 5;
	spectrumFramePeriod = 0;
	paceP = 100.0;
	paceJ = 3.0;
	paceLag = 25.0;
	paceNext = 0.0;
	paceLastArr = 0;
	paceValid = false;
	paceOdd = 0;
	trxAccMs = 0.0;
	lvlTopDb = -30.0;
	lvlBottomDb = -120.0;
	panMouse = PAN_NONE;
	panTuneAccHz = 0.0;
	panLastPx = 0;
	ruleClickPending = false;
	ruleClickObj = 0;
	panBaseFreqDDS = panBaseFilterHz = 0;
	panBaseFilter2 = 0.0;
	panPressX = 0.0;
	wfLinePeriodMs = 0;
	wfCarryMs = 0.0;
	wfAccN = 0;
	wfAccMs = 0.0;
	wfAccF0 = wfAccF1 = 0.0;
	smChains = 1;
	smPhase = 0;
	curFramePlayMs = 0.0;
	remotePacing = false;
	rpStarted = false;
	rpAcc = 0.0;
	rpLast = 0;
	wfRhi = 0;
	// the waterfall on QRhi: the lines of the same ring (IMAGE_LEN * WF_TEX_H_CNT)
	wfRhi = new WfRhi(IMAGE_LEN * WF_TEX_H_CNT);
	ctx.setReleaseHook(this, [this]() { wfRhi->release(); });
	wfLineMs = -1.0e12;
	iirAlpha = 1.0f;
	avgStepMs = 20;
	avgPreMs = 0;
	wrSetting = 30;
	iirValid = false;
	newWfFrame = false;
	wfOld.assign(BUFF_SIZE, -160.0f);
	wfNew.assign(BUFF_SIZE, -160.0f);
	wfTarget.assign(BUFF_SIZE, -160.0f);
	wfOldValid = false;
	wfFrameTime = 0;
	wfLinesTotal = 0;
	wfLinesDone = 0;
	wfRand = 0x9E3779B9u;
	wfClock.start();

	devLast.db.assign(BUFF_SIZE, -150.0f);
	devLast.centerHz = 0;
	devLast.spanHz = 1;
	devLast.rate = 0;
	devLast.noiseDb = -150.0f;
	devLast.timeMs = 0;
	devLast.valid = false;
	for(int i = 0; i < 6; i++)
		devCache[i] = devLast;
	devSm = devLast;
	wfFillDb = -150.0f;
	wfFillSpread = 1.0f;
	wfLutMode = -1;
	wfNoiseVis = -150.0f;
	wfNoiseVisValid = false;
	bandPlanInset = 0.0;
	txAnywhere = false;
	infoFontDescent = 3;
	memset(wfLut, 0, sizeof(wfLut));
	wfNoiseBins = 1.0f;
	wfNoiseRand = 0x2545F491u;
	wfRowsTotal = 0;
	devNewFrame = false;
	devRaw.assign(BUFF_SIZE, -150.0f);
	devSmooth.assign(BUFF_SIZE, -150.0f);
	devKeyF0 = devKeyF1 = 0;
	devKeyN = 0;
	devSmoothValid = false;
	dbLabelShift = 0;
	levelComp = 0.0f;
	adcClipOn = false;
	ovfTex = 0;
	ovfTexH = ovfTexW = ovfAreaH = ovfWinW = 0;
	gainValid = false;
	lastGain = 0.0f;
	noiseRef = 0.0f;
	noiseRefValid = false;
	floorDb = -200.0;
	floorGain = 0.0f;
	floorSerial = floorTaken = 0;
	pan3d = new Pan3D;
	pan3dStack = new Pan3DStack;
	pan3dRowMs = 0.0;
	pan3dOn = false;
	pan3dTex = 0;
	pan3dTexW = pan3dTexH = 0;
	pan3dImgW = pan3dImgH = 0;
	pan3dImgNew = false;
	pan3dNextMs = 0.0;
	zoomAnchorS = 0;
	zoomAnchorX = 0;
	zoomCenterX = 0;
	wfRowF0.assign(IMAGE_LEN * WF_TEX_H_CNT, 0.0);
	wfRaw.assign((size_t)IMAGE_LEN * WF_TEX_H_CNT * WF_TEX_W_CNT * IMAGE_LEN, WF_RAW_EMPTY);
	wfRecolorPending = false;
	wfRowF1.assign(IMAGE_LEN * WF_TEX_H_CNT, 0.0);
	wfRowN.assign(IMAGE_LEN * WF_TEX_H_CNT, 0);
	wfRowsWritten = 0;
	wfNewF0 = wfNewF1 = wfOldF0 = wfOldF1 = wfTgtF0 = wfTgtF1 = 0;
	wfNewN = wfOldN = wfTgtN = 0;
	SizeSpBuff = 4096;
	pBuff = new float[BUFF_SIZE];
	pSpBuff = new float[BUFF_SIZE];
	BufWf = new float[BUFF_SIZE];
	for(int i = 0; i < BUFF_SIZE; i++)
	{
		pBuff[i] = -200.0f;
		pSpBuff[i] = -200.0f;
		BufWf[i] = -120.0f;
	}
	pCircleBuff = new float *[CIRCLE_BUFF_SIZE];
	for(int i = 0; i < CIRCLE_BUFF_SIZE; i++)
	{
		pCircleBuff[i] = new float[BUFF_SIZE];
	}
	for(int i = 0; i < CIRCLE_BUFF_SIZE; i++)
		for(int j = 0; j < BUFF_SIZE; j++)
			pCircleBuff[i][j] = -200;

	for(int j = 0; j < NUM_MEANE_BUFF; j++)
	{
		MeanMin[j] = -130;
		MeanMax[j] = 20;
	}
	memset(MedianTimeBuff[0], 0.0f, sizeof(MedianTimeBuff[0]));
	memset(MedianTimeBuff[1], 0.0f, sizeof(MedianTimeBuff[1]));
	memset(MedianTimeBuff[2], 0.0f, sizeof(MedianTimeBuff[2]));

	for(int i = 0; i < 7; i++)
	{
		for(int j = 0; j < BUFF_SIZE; j++)
			MedianTimeBuff[i][j] = -200.0;
	}
	TimerMeanBuff.start(PAN_UPDATE);
	TimerId = startTimer(30);

	connect(&TimerDrawFilterEdges, SIGNAL(timeout()), this, SLOT(FilterEdges()));
	connect(&TimerDrawFilterEdges2, SIGNAL(timeout()), this, SLOT(FilterEdges2()));
	connect(&TimerDbmPos, SIGNAL(timeout()), this, SLOT(DbmPos()));
	connect(&TimerFilterPos, SIGNAL(timeout()), this, SLOT(FilterPos()));
	connect(&TimerFilter2Pos, SIGNAL(timeout()), this, SLOT(Filter2Pos()));
	connect(&TimerAutosetDbm, SIGNAL(timeout()), this, SLOT(AutosetDbm()));
	connect(pPanOpt->ui.cbPowerChange, SIGNAL(currentIndexChanged(int)), this, SLOT(SetPowerComp(int)));
	connect(pPanOpt->ui.chbPanInfo, SIGNAL(stateChanged(int)), this, SLOT(SetVisibleInfo(int)));	// Info (Display settings)
	connect(pPanOpt->chbBandPlan, &QCheckBox::toggled, this, [this](bool) { isUpdate = true; });
	connect(pPanOpt->chbHamOnly, &QCheckBox::toggled, this, [this](bool) { isUpdate = true; });
	connect(pPanOpt->cbBandPlanStyle, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) { isUpdate = true; });
	// a new palette: the whole waterfall is recoloured (in the GL context, drawDeviceWaterfall)
	connect(pPanOpt->ui.cbWfMode, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) { wfRecolorPending = true; isUpdate = true; });
	// Brightness / Contrast: the whole waterfall recoloured at once too
	connect(pPanOpt->ui.sbWfMinOffset, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { wfRecolorPending = true; isUpdate = true; });
	connect(pPanOpt->ui.sbWfMaxOffset, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { wfRecolorPending = true; isUpdate = true; });
	connect(&TimerChangedFilter, SIGNAL(timeout()), this, SLOT(SlotChangeFilter()));
	connect(&TimerPichPos, SIGNAL(timeout()), this, SLOT(PichPos()));
	connect(&TimerPichPos2, SIGNAL(timeout()), this, SLOT(PichPos2()));
	connect(&TimerMousePos, SIGNAL(timeout()), this, SLOT(SlotMousePos()));
	connect(pPanOpt->ui.cbStepFilter, SIGNAL(currentIndexChanged(int)), this, SLOT(SetStepFilter(int)));
	connect(&TimerTxToRx, SIGNAL(timeout()), this, SLOT(SlotTxToRx()));
	connect(pPanOpt->ui.slSpGradSaturation, SIGNAL(valueChanged(int)), this, SLOT(ChangedAlphaColorSp(int)));
	connect(pPanOpt->ui.slSpGradBrightness, SIGNAL(valueChanged(int)), this, SLOT(ChangedAlphaColorSp(int)));
	connect(pPanOpt->ui.slTrancpSpectrum, SIGNAL(valueChanged(int)), this, SLOT(ChangedAlphaColorSp(int)));
	connect(pPanOpt->ui.slTrancpTop, SIGNAL(valueChanged(int)), this, SLOT(ChangedAlphaColorSp(int)));
	connect(pPanOpt->ui.cbAutoLevel, SIGNAL(currentIndexChanged(int)), this, SLOT(SetTypeAutomatic(int)));
	connect(pPanOpt, SIGNAL(SignalChangeStyle(int)), this, SLOT(ChangedAlphaColorSp(int)));

	ChangedAlphaColorSp(0);
	resize(800, 600);
	BeginX = -1.0/(sScaleRuleX + dScaleRuleX) - (sPosZoomPan + dPosZoomPan)*(1.0/(sScaleRuleX + dScaleRuleX)) + (sPosZoomPan + dPosZoomPan);
	EndX   = 1.0/(sScaleRuleX + dScaleRuleX) - (sPosZoomPan + dPosZoomPan)*(1.0/(sScaleRuleX + dScaleRuleX)) + (sPosZoomPan + dPosZoomPan);
	Len = BeginX + 1;
	Step = 2.0/SizeSpBuff;
	StepCount = ((int)(Len/Step));
	GridStep = 20000*2.0/SampleRate;
	BeginGrid = -1.0;
	IsDrawFilterEdges = false;
	IsPressFilterEdges = false;
	IsDrawFilterEdges2 = false;
	IsPressFilterEdges2 = false;
	AlphaColor = 0;
	AlphaColor2 = 0;
	AlphaColorDbm = 0.4;
	sLenDbmY = 100.0;
	dLenDbmY = 0.0;
	sOffsetDbm = -120.0;
	dOffsetDbm = 0.0;
	AlphaColorCF = 0.0;
	AlphaColorCF2 = 0.0;
	alphaRitLim = 0.0;
	offsetDbm = sOffsetDbm;
	scaleDbm = sLenDbmY;
	LowDb = -150;
	HighDb = 50;
	IndxSubTexture = 0;
	SaveOffsetDbm = sOffsetDbm + dOffsetDbm;
	SaveLenDbmY = sLenDbmY + dLenDbmY;
	PosYNum = oy2_5/(1.0-posRule)*SaveLenDbmY;
	LastPosObject = (OBJECTS)faceAtPosition(QPoint(width()-10, height()-10));
	ActionObject = UNPRESSED;
	IsVisibleInfo = pPanOpt->ui.chbPanInfo->isChecked();	// Info (Display settings, on by default)
	SignalDds = sFreqDDS;
	SignalFilter = sFreqFilter1 + dFreqFilter1;
	SignalBandHigh = (sBandPassHigh + dBandPassHigh);
	SignalBandLow = (sBandPassLow + dBandPassLow);
	SignalFilter2 = (sFilter2 + dFilter2);
	SignalBandHigh2 = (sBandPassHigh2 + dBandPassHigh2);
	SignalBandLow2 = (sBandPassLow2 + dBandPassLow2);
	TimerSignalDds.start(PAN_UPDATE);
	timerAlphaColor.start(20);
	connect(&TimerSignalDds, SIGNAL(timeout()), this, SLOT(SlotChangedParametersFreq()));
	connect(&timerAlphaColor, SIGNAL(timeout()), this, SLOT(SlotRitColor()));
	connect(pPanOpt, SIGNAL(ChangeSettings()), this,SLOT(SlotChangedSettings()));
	connect(this, SIGNAL(ChangeZoom(double)), pPanOpt, SLOT(setZoom(double)));
	connect(this, SIGNAL(ChangeZoomPos(double)), pPanOpt, SLOT(setZoomPos(double)));

	pitchVal = 0;
	isRitOn = false;
	ritValue = 0;
	ritLimLow = 0;
	ritLimHigh = 0;
	glRitLimLow = 0.0;
	glRitLimHigh = 0.0;

	SetPowerComp(pPanOpt->ui.cbPowerChange->currentIndex());
	SetStepDbm();
	SetStepGrid();
}

// Background picture over the panorama area (posRule..1).
// When the panorama and the picture have different proportions, the difference is shared
// between squeezing and cropping: k = mismatch factor, the picture is squeezed by k^BG_MIX
// (but not more than BG_MAX_SQUEEZE) along the too long side and only the rest is cropped,
// symmetrically. So most of the picture stays visible and the distortion stays moderate;
// the picture changes smoothly while the window is resized.
void Panarama::drawBackgroundImage(int idx)
{
	const double BG_MIX = 0.6;			// 0 = crop only, 1 = squeeze only
	const double BG_MAX_SQUEEZE = 1.8;
	if(idx < 0 || idx >= bgTexture.size() || bgTexture[idx] == 0)
		return;
	double regW = width();
	double regH = (1.0 - posRule)*height()/2.0;
	double iw = bgImage[idx].width();
	double ih = bgImage[idx].height();
	if(regW < 1.0 || regH < 1.0 || iw < 1.0 || ih < 1.0)
		return;
	double r = (regW/regH)/(iw/ih);			// > 1: panorama wider than the picture
	double k = (r >= 1.0) ? r : 1.0/r;
	double squeeze = qMin(BG_MAX_SQUEEZE, pow(k, BG_MIX));
	double frac = squeeze/k;				// part of the too long side that is shown
	double fracU = 1.0, fracV = 1.0;
	if(r >= 1.0)
		fracV = frac;						// picture squeezed vertically, top/bottom cropped
	else
		fracU = frac;						// picture squeezed horizontally, sides cropped
	double u0 = (1.0 - fracU)/2.0, u1 = u0 + fracU;
	double v0 = (1.0 - fracV)/2.0, v1 = v0 + fracV;	// v 0 = the top of the picture
	ctx.texRect(bgTexture[idx], -1.0, posRule, 1.0, 1.0, 0.0, u0, v1, u1, v0);
}

Panarama::~Panarama()
{
	ctx.removeReleaseHook(this);
	delete wfRhi;
	wfRhi = 0;
	delete pan3d;				// stops its worker thread
	delete pan3dStack;
	delete pRulePixmap;

	delete[] BufWf;
	delete[] pBuff;
	delete[] pSpBuff;

	for(int i = 0; i < CIRCLE_BUFF_SIZE; i++)
		delete[] pCircleBuff[i];
	delete[] pCircleBuff;

	// no GL calls here (releaseGL is called from closeEvent): at exit the context may be gone;
	// the fonts free their GL lists only with a current context
	glReleased = true;
	spotTex.clear();
	delete info_font;
	delete bandplan_font;
	delete dbm_font;
	delete band_font;
	delete cursor_font;
	delete rule_font;
}

void Panarama::releaseGL()
{
	if(glReleased)
		return;
	glReleased = true;
	// the textures are the CPU copies of rgl::Context (no GL context needed); its GPU objects go
	// with the QRhi
	if(!isValid())
		return;
	spotTexClear();
	delete info_font;
	delete bandplan_font;
	delete dbm_font;
	delete band_font;
	delete cursor_font;
	delete rule_font;
	info_font = bandplan_font = dbm_font = band_font = cursor_font = rule_font = 0;
}

void Panarama::SetBand(int band)
{
	if(band > 13)
		bandNum = 13;
	else if(band < 0)
		bandNum = 0;
	else
		bandNum = band;
}

void Panarama::initializeGL()
{
	// the pictures: textures as they are (row 0 = the top), linear; the scale picture nearest
	auto picture = [this](const QImage &img, bool linear) {
		GLuint t = ctx.texNew();
		ctx.texSampling(t, linear);
		ctx.texImage(t, img);
		return t;
	};
	LeftRange = picture(pLeftRange->toImage(), true);
	RightRange = picture(pRightRange->toImage(), true);
	{
		// the field of the frequency scale (v314): as the bottom panel (the status bar) - the field
		// of the window and its line at the top (was the picture images/rule.png)
		QImage rule(qMax(1, pRulePixmap->width()), qMax(2, pRulePixmap->height()), QImage::Format_ARGB32);
		rule.fill(Theme::qcolor("color.statusbar.background"));
		const QRgb line = Theme::qcolor("color.statusbar.line").rgb();
		for(int x = 0; x < rule.width(); x++)
			rule.setPixel(x, 0, line);
		RuleTexture = picture(rule, false);
	}
	for(int i = 0; i < bgImage.size(); i++)
		bgTexture[i] = bgImage[i].isNull() ? 0 : picture(bgImage[i], true);

	BeginX = -1.0/(sScaleRuleX + dScaleRuleX) - (sPosZoomPan + dPosZoomPan)*(1.0/(sScaleRuleX + dScaleRuleX)) + (sPosZoomPan + dPosZoomPan);
	EndX   = 1.0/(sScaleRuleX + dScaleRuleX) - (sPosZoomPan + dPosZoomPan)*(1.0/(sScaleRuleX + dScaleRuleX)) + (sPosZoomPan + dPosZoomPan);

	Len = BeginX + 1;
	StepCount = ((int)(Len/Step));

	// (the waterfall: WfRhi - its texture is made in its prepare)
	StepMoveGrid = 0;
	sPosRule = 250;
	dPosRule = 0;
	posRule = 1.0 - sPosRule*2.0/height();
	lenRule = RULE_HEIGH*2.0f/height();

	infoFontDescent = QFontMetrics(QFont("Verdana", 8)).descent();
	createFonts();
}



// The texts of the panorama (glyph atlases made for the device pixel ratio of the screen: made
// again when the window goes to a screen with another Windows display scale)
void Panarama::createFonts()
{
	delete info_font;
	delete bandplan_font;
	delete dbm_font;
	delete cursor_font;
	delete band_font;
	delete rule_font;
	info_font = new PanFont(this, &ctx, QFont("Verdana", 8));
	bandplan_font = new PanFont(this, &ctx, QFont("Verdana", 8), false);
	dbm_font = new PanFont(this, &ctx, QFont("Verdana", 8));
	cursor_font = new PanFont(this, &ctx, QFont("Verdana", 10));
	band_font = new PanFont(this, &ctx, QFont("Calibri", 12, QFont::Bold));
	// the frequency scale (v314): as the labels of the main window (EQ: 400 ...) - the font of the
	// program, plain, no outline; its colour: color.text.primary (DrawGrid)
	rule_font = new PanFont(this, &ctx, QApplication::font(), false);
}

void Panarama::paintGL()
{
	if(glReleased)
		return;					// the program is closing (releaseGL)
	if(height() == 0 || width() == 0)
		return;

	BeginX = -1.0/(sScaleRuleX + dScaleRuleX) - (sPosZoomPan + dPosZoomPan)*(1.0/(sScaleRuleX + dScaleRuleX)) + (sPosZoomPan + dPosZoomPan);
	EndX   = 1.0/(sScaleRuleX + dScaleRuleX) - (sPosZoomPan + dPosZoomPan)*(1.0/(sScaleRuleX + dScaleRuleX)) + (sPosZoomPan + dPosZoomPan);
	// strip height: the text height and 2 px above and below it
	bandPlanInset = (pPanOpt->chbBandPlan->isChecked() && info_font)
	                ? (info_font->height() + 4) * ScaleWindowY : 0.0;
	{
		// v328: the log of the first frame (a slow tablet showed a picture before its own background)
		if(framesPainted++ == 0)
		{
			qInfo("panorama: first frame, background %d picture %d, %dx%d", pPanOpt->ui.comboBox_2->currentIndex(),
			      pPanOpt->ui.comboBox_3->currentIndex(), width(), height());
		}
	}
	DrawBackground();
	DrawRule();
	if(IsEnableSp)
		DrawSpectr();
	DrawBandPlan();

	DrawZoomer();
	DrawGrid();
	if((1.0-posRule)/ScaleWindowY > 50)
		DrawDbm();
	if(dbScale)
	{
		// v335: the dB scale widget follows the scale of the panorama
		const double sig[7] = { SaveOffsetDbm, SaveLenDbmY, posRule, StepDbm, dbLabelShift, (double)height(),
		                         wfMsPerRow()*devicePixelRatioF() + pan3dHeightPx()*1e6 };
		if(memcmp(sig, dbSig, sizeof(sig)) != 0)
		{
			memcpy(dbSig, sig, sizeof(sig));
			dbScale->update();
		}
	}
	DrawAdcOvf();
	DrawFilter();
	DrawWaterfall();
	if(IsWindow)
		DrawCursor();
	DrawSpots();			// last: nothing on top of the spot boxes
	HEAP_CHECK("Panorama paint", 50);
}
// "ADC CLIP" (ADC overload, the CLIP byte of the RX0 packets, shown while it is 1 - the timing
// is made in the FPGA): large red text, 50 % transparent (the grid and the spectrum show
// through), at the top left of the spectrum area, its height half of the spectrum area (scales
// with the window, not wider than 45 % of it)
void Panarama::setAdcClip(bool on)
{
	if(on == adcClipOn)
		return;
	adcClipOn = on;
	isUpdate = true;
}

void Panarama::DrawAdcOvf()
{
	if(!adcClipOn)
		return;
	const int areaH = qRound((1.0 - posRule)/ScaleWindowY);	// spectrum area, pixels
	if(areaH < 16)
		return;
	const qreal dpr = devicePixelRatioF();			// the image in screen pixels (display scale)
	if(ovfTex == 0 || areaH != ovfAreaH || width() != ovfWinW || dpr != ovfDpr)	// rebuilt for every new size (both ways)
	{
		// the text image for this size: pixel size so that the glyphs take half the area height
		QFont f("Arial");
		f.setBold(true);
		int px = qMax(8, areaH/2);
		f.setPixelSize(px);
		QFontMetrics fm(f);
		const QString txt = "ADC CLIP";
		int w = fm.horizontalAdvance(txt);
		const int maxW = qMax(40, (int)(width()*0.45));
		if(w > maxW)
		{
			px = qMax(8, px*maxW/w);
			f.setPixelSize(px);
			fm = QFontMetrics(f);
			w = fm.horizontalAdvance(txt);
		}
		const int h = fm.ascent() + fm.descent();
		QImage img(qCeil((w + 4)*dpr), qCeil((h + 2)*dpr), QImage::Format_ARGB32_Premultiplied);
		img.setDevicePixelRatio(dpr);			// painted in the widget's pixels
		img.fill(Qt::transparent);
		{
			QPainter p(&img);
			p.setRenderHint(QPainter::TextAntialiasing, true);
			p.setFont(f);
			p.setPen(QColor(255, 0, 0));
			p.drawText(2, 1 + fm.ascent(), txt);
		}
		if(ovfTex == 0)
		{
			ovfTex = ctx.texNew();
			ctx.texSampling(ovfTex, true);
		}
		ctx.texImage(ovfTex, img);			// row 0 = the top of the picture
		ovfTexW = w + 4;						// the widget's pixels
		ovfTexH = h + 2;
		ovfAreaH = areaH;
		ovfWinW = width();
		ovfDpr = dpr;
	}
	const double x0 = -1.0 + 45*ScaleWindowX;		// right of the dB scale
	const double y1 = 1.0 - 4*ScaleWindowY;
	const double x1 = x0 + ovfTexW*ScaleWindowX;
	const double y0 = y1 - ovfTexH*ScaleWindowY;
	// over everything, 50 % transparent
	const rgl::Context::DrawState saved = ctx.drawState();
	ctx.setDepthTest(false);
	ctx.setBlend(true);
	ctx.texRect(ovfTex, x0, y0, x1, y1, -0.1, 0.0, 1.0, 1.0, 0.0, QColor::fromRgbF(1.0, 1.0, 1.0, 0.5));
	ctx.setDrawState(saved);
}

void Panarama::resizeGL(int width, int height)
{
	if(glReleased)
		return;
	isUpdate = true;		// new width: the per-pixel spectrum must be recalculated
	if(info_font && info_font->devicePixelRatio() != devicePixelRatioF())
		createFonts();		// another display scale (the window went to another screen)
	if(height <= 0)
		return;

	HeighRule = RULE_HEIGH*2.0/height;
	ScaleWindowX = 2.0/width;
	ScaleWindowY = 2.0/height;

	oy1 = ScaleWindowY;
	oy2_5 = 2.5*ScaleWindowY;
	oy5 = 5*ScaleWindowY;
	oy10 = 10*ScaleWindowY;
	oy20 = 20*ScaleWindowY;
	oy30 = 30*ScaleWindowY;

	ox1 = ScaleWindowX;
	ox2_5 = 2.5*ScaleWindowX;
	ox5 = 5*ScaleWindowX;
	ox10 = 10*ScaleWindowX;
	ox20 = 20*ScaleWindowX;
	ox30 = 30*ScaleWindowX;

	BeginX = -1.0/(sScaleRuleX + dScaleRuleX) - (sPosZoomPan + dPosZoomPan)*(1.0/(sScaleRuleX + dScaleRuleX)) + (sPosZoomPan + dPosZoomPan);
	EndX   = 1.0/(sScaleRuleX + dScaleRuleX) - (sPosZoomPan + dPosZoomPan)*(1.0/(sScaleRuleX + dScaleRuleX)) + (sPosZoomPan + dPosZoomPan);

	Len = BeginX + 1;
	StepCount = ((int)(Len/Step));

	OffsetNum = (1.5*ox10)/(sScaleRuleX + dScaleRuleX);
	PosYNum = oy2_5/(1.0-posRule)*SaveLenDbmY;

	if(sPosRule > (height-RULE_HEIGH))
		posRule = 1.0 - (height - RULE_HEIGH)*2.0/height;
	else
		posRule = 1.0 - sPosRule*2.0/height;
	lenRule = RULE_HEIGH*2.0f/height;
	isUpdate = true;

	SetStepGrid();
	SetStepDbm();
}
// Cursor over the filter: the filter passband (a rectangle) with arrows to the sides,
// white with a black outline so it shows on any background; hot spot in the centre
static const QCursor &filterCursor()
{
	static QCursor cur = []() {
		QPixmap pm(32, 32);
		pm.fill(Qt::transparent);
		QPainter p(&pm);
		p.setRenderHint(QPainter::Antialiasing, true);
		p.setBrush(Qt::NoBrush);
		QPainterPath path;
		path.addRect(QRectF(11.5, 7.5, 9.0, 17.0));
		path.moveTo(2.5, 16.0);  path.lineTo(9.0, 16.0);
		path.moveTo(5.5, 13.0);  path.lineTo(2.5, 16.0);  path.lineTo(5.5, 19.0);
		path.moveTo(29.5, 16.0); path.lineTo(23.0, 16.0);
		path.moveTo(26.5, 13.0); path.lineTo(29.5, 16.0); path.lineTo(26.5, 19.0);
		p.setPen(QPen(Qt::black, 3.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
		p.drawPath(path);
		p.setPen(QPen(Qt::white, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
		p.drawPath(path);
		p.end();
		return QCursor(pm, 16, 16);
	}();
	return cur;
}

void Panarama::mousePressEvent(QMouseEvent *event)
{
	posPress = event->pos();
	PresPosX = evX(event)*ScaleWindowX - 1.0;
	PresPosY = 1.0 - evY(event)*ScaleWindowY;
	PresPosX2 = PresPosX;
	PresPosY2 = PresPosY;

	isUpdate = true;

	Object = (OBJECTS)faceAtPosition(event->pos());

	// a click on a receiver's filter makes that receiver the active one
	if(event->button() == Qt::LeftButton && IsFilter2)
	{
		if(Object == MAIN_FILTER2 || Object == BAND_FILTER2 || Object == LEFT_BAND2 || Object == RIGHT_BAND2 || Object == PITCH2)
			emit rxFocusRequest(1);
		else if(Object == MAIN_FILTER || Object == BAND_FILTER || Object == LEFT_BAND || Object == RIGHT_BAND || Object == PITCH)
			emit rxFocusRequest(0);
	}

	// a click on a spot box: tuned to the spot (the main window: the mode, then tuneToHz)
	if(event->button() == Qt::LeftButton && !leftHanded())
	{
		const int si = spotAt(event->pos());
		if(si >= 0 && txMouseAllowed(event->button(), WATERFALL))
		{
			const SpotMark m = spotMarks[si];
			ActionObject = UNPRESSED;
			panMouse = PAN_NONE;
			ruleClickPending = false;
			spotPress = true;
			isUpdate = true;
			emit spotClicked(m.hz, m.mode, m.call);
			return;
		}
	}

	// zoom anchor: the data point under the cursor (used by the right-button zoom on the scale)
	{
		double z = sScaleRuleX + dScaleRuleX;
		double p = sPosZoomPan + dPosZoomPan;
		double t1 = p;		// the mapping of the filter, the grid and the mouse (screenXForHz)
		zoomAnchorS = PresPosX;
		zoomAnchorX = t1 + (PresPosX - t1)/z;
		zoomCenterX = t1 + (0.0 - t1)/z;
	}

	// transmission: no frequency change - only the zoom (right button on the frequency scale)
	// and, without the TX spectrum, the dB scale
	if(!txMouseAllowed(event->button(), Object))
	{
		ActionObject = UNPRESSED;
		ruleClickPending = false;
		return;
	}

	// Frequency scale and its triangle (ZOOMER): a short left click retunes the panorama
	// (ruleClickToX, zoomerClick); holding / dragging keeps the old action (decided on the
	// move or the release)
	ruleClickPending = false;
	if((Object == RULE || Object == ZOOMER) && event->button() == Qt::LeftButton && !LockScreen && !LockGrid)
	{
		ruleClickPending = true;
		ruleClickObj = Object;
		ruleClickTimer.start();
	}

	// Panorama (spectrum area) and waterfall: new tuning logic, see Panarama.h (panMouse)
	if((Object == GRID || Object == WATERFALL) && (event->button() == Qt::LeftButton || event->button() == Qt::RightButton))
	{
		bool tune = (event->button() == Qt::LeftButton) != leftHanded();
		IsMoveGrid = false;
		StepMoveGrid = 0.0;
		autoStepFreq = 0;
		if(tune)
		{
			if(LockScreen || LockFilter)
				return;
			panMouse = PAN_TUNE;
			ActionObject = PRESS_LEFT_GRID;
			if(rx2Active())
			{
				panTune2ToX(PresPosX);		// the second receiver is the active one
				panTuneAccHz = filter2Hz();
			}
			else
			{
				panTuneToX(PresPosX);
				panTuneAccHz = sFreqFilter1;
			}
			panLastPx = evX(event);
		}
		else
		{
			if(LockScreen || LockGrid)
				return;
			panMouse = PAN_DRAG;
			ActionObject = PRESS_RIGHT_GRID;
			panBaseFreqDDS = sFreqDDS + dFreqDDS;
			panBaseFilterHz = sFreqFilter1 + dFreqFilter1;
			panBaseFilter2 = sFilter2 + dFilter2;
			panPressX = PresPosX;
		}
		isUpdate = true;
		return;
	}

	if(event->buttons() & Qt::LeftButton)
	{
		if(!leftHanded())
		{
			switch(Object)
			{
			case WATERFALL:
			case GRID:
				IsMoveGrid = false;
				//
				if(!pPanOpt->ui.chbChangeDDS->isChecked())
				{
					if(LockGrid)
						return;

					if(!IsFilter2 || (IsFilter2 && IsCrossF1))
					{
						sDDSFreq -= ((MovePosX - sPosZoomPan - dPosZoomPan))/(sScaleRuleX + dScaleRuleX) + (sPosZoomPan+dPosZoomPan - sFilter-dFilter) - sPich;
						sFreqDDS = qRound((sDDSFreq)*SampleRate/2.0);
						sFreqDDS = snapDdsHz(sFreqDDS);		// receiver frequency on the Step grid
						sDDSFreq = sFreqDDS*2.0/SampleRate;
						dDDSFreq = 0.0;
					}
					else if(IsFilter2 && !IsCrossF1)
					{
							sDDSFreq -= ((MovePosX - sPosZoomPan - dPosZoomPan))/(sScaleRuleX + dScaleRuleX) + (sPosZoomPan+dPosZoomPan - sFilter2-dFilter2) - sPich2;
						sFreqDDS = qRound((sDDSFreq)*SampleRate/2.0);
						sFreqDDS = snapDdsHz(sFreqDDS);		// receiver frequency on the Step grid
						sDDSFreq = sFreqDDS*2.0/SampleRate;
						dDDSFreq = 0.0;
					}
				}
				else
				{
					if(LockFilter)
						return;

					if(!IsFilter2 || (IsFilter2 && IsCrossF1))
					{
						if(!isRitOn)
						{
							sFilter = ((MovePosX - sPosZoomPan - dPosZoomPan))/(sScaleRuleX + dScaleRuleX) + (sPosZoomPan+dPosZoomPan) - sPich;
							sFreqFilter1 = qRound((sFilter)*SampleRate/2.0);
							sFreqFilter1 = snapFilterHz(sFreqFilter1);	// receiver frequency on the Step grid
							sFilter = sFreqFilter1*2.0/SampleRate;
							dFilter = 0.0;
							dFreqFilter1 = 0;
						}
						else
						{
							float tmpPos = ((MovePosX - sPosZoomPan - dPosZoomPan))/(sScaleRuleX + dScaleRuleX) + (sPosZoomPan+dPosZoomPan) - sPich;
							if(tmpPos > (sFilter + RIT_LIMIT*2.0/SampleRate) || tmpPos < (sFilter - RIT_LIMIT*2.0/SampleRate))
							{
								isOutOfRit = true;
								return;
							}
							sRit = tmpPos - sFilter;
							sRitValue = sRit*SampleRate/2.0;
						}
					}
					else if(IsFilter2 && !IsCrossF1)
					{
						sFilter2 = ((MovePosX - sPosZoomPan - dPosZoomPan))/(sScaleRuleX + dScaleRuleX) + (sPosZoomPan+dPosZoomPan) - sPich2;
						dFilter2 = 0.0;
					}
				}
				break;
			default:
				break;
			}
		}
		else
		{
			if((Object == WATERFALL) || (Object == GRID))
			{
				if(pPanOpt->ui.chbGridMoving->isChecked() && !LockGrid)
				{
					freqStart = evX(event);
					gridTimer.start();
					timeStart = gridTimer.getMilliSeconds();
					autoStepFreq = 0;
				}
			}
		}
	}
	else if(event->buttons() & Qt::RightButton)
	{
		if(leftHanded())
		{
			switch(Object)
			{
			case WATERFALL:
			case GRID:
				IsMoveGrid = false;
				if(!pPanOpt->ui.chbChangeDDS->isChecked())
				{
					if(Object == GRID)
						StepMoveGrid = 0.0;
					if(LockGrid)
						return;

					if(!IsFilter2 || (IsFilter2 && IsCrossF1))
					{
						sDDSFreq -= ((MovePosX - sPosZoomPan - dPosZoomPan))/(sScaleRuleX + dScaleRuleX) + (sPosZoomPan+dPosZoomPan - sFilter-dFilter) - sPich;
						sFreqDDS = qRound((sDDSFreq)*SampleRate/2.0);
						sFreqDDS = snapDdsHz(sFreqDDS);		// receiver frequency on the Step grid
						sDDSFreq = sFreqDDS*2.0/SampleRate;
						dDDSFreq = 0.0;
					}
					else if(IsFilter2 && !IsCrossF1)
					{
						sDDSFreq -= ((MovePosX - sPosZoomPan - dPosZoomPan))/(sScaleRuleX + dScaleRuleX) + (sPosZoomPan+dPosZoomPan - sFilter2-dFilter2) - sPich2;
						sFreqDDS = qRound((sDDSFreq)*SampleRate/2.0);
						sFreqDDS = snapDdsHz(sFreqDDS);		// receiver frequency on the Step grid
						sDDSFreq = sFreqDDS*2.0/SampleRate;
						dDDSFreq = 0.0;
					}
				}
				else
				{
					if(LockFilter)
						return;

					if(!IsFilter2 || (IsFilter2 && IsCrossF1))
					{
						if(!isRitOn)
						{
							sFilter = ((MovePosX - sPosZoomPan - dPosZoomPan))/(sScaleRuleX + dScaleRuleX) + (sPosZoomPan+dPosZoomPan) - sPich;//(MovePosX - sFilter-dFilter)/(sScaleRuleX + dScaleRuleX) + sFilter+dFilter - sPich;
							sFreqFilter1 = qRound((sFilter)*SampleRate/2.0);
							sFreqFilter1 = snapFilterHz(sFreqFilter1);	// receiver frequency on the Step grid
							sFilter = sFreqFilter1*2.0/SampleRate;
							dFilter = 0.0;
							dFreqFilter1 = 0;
						}
					}
					else if(IsFilter2 && !IsCrossF1)
					{
						sFilter2 = ((MovePosX - sPosZoomPan - dPosZoomPan))/(sScaleRuleX + dScaleRuleX) + (sPosZoomPan+dPosZoomPan) - sPich2;
						dFilter2 = 0.0;
					}
				}
				break;
			default:
				break;
			}
		}
		else
		{
			if((Object == WATERFALL) || (Object == GRID))
			{
				if(pPanOpt->ui.chbGridMoving->isChecked() && !LockGrid)
				{
					freqStart = evX(event);
					gridTimer.start();
					timeStart = gridTimer.getMilliSeconds();
					autoStepFreq = 0;
				}
			}
		}
	}
	else if(event->buttons() & Qt::MiddleButton)
	{
		if(!IsFilter2)
		{
			if(Object == GRID)
			{
				switch(Cursor)
				{
				case NON_CROSS:
					Cursor = CROSS;
					break;
				case CROSS:
					Cursor = HORIZONTAL;
					break;
				case HORIZONTAL:
					Cursor = VERTICAL;
					break;
				case VERTICAL:
					Cursor = NON_CROSS;
					break;
				default:
					Cursor = CROSS;
					break;
				}
				pPanOpt->PanOption.TypeCursor = (int)Cursor;
			}
		}
		else
			IsCrossF1 = !IsCrossF1;
	}
}
void Panarama::mouseMoveEvent(QMouseEvent *event)
{
	posMove = event->pos();
	LastPosObject = (OBJECTS)faceAtPosition(event->pos());
	MovePosX = evX(event)*ScaleWindowX - 1.0;
	MovePosY = 1.0 - evY(event)*ScaleWindowY;
	LastPos = event->pos();
	if(spotPress && event->buttons() != Qt::NoButton)
		return;				// pressed on a spot box
	if(event->buttons() == Qt::NoButton)
	{
		// a spot box under the pointer: the hand, its details
		const int si = spotAt(event->pos());
		if(si != spotHover)
		{
			spotHover = si;
			isUpdate = true;
			if(si >= 0)
				QToolTip::showText(evGlobalPos(event), spotMarks[si].tip, this);
			else
				QToolTip::hideText();
		}
		if(si >= 0)
		{
			setCursor(Qt::PointingHandCursor);
			return;
		}
	}
	if(event->buttons() != Qt::NoButton && !txMouseAllowed(event->buttons(), Object))
		return;				// transmission: only the zoom (and the dB scale)
	if(panMouse != PAN_NONE)
	{
		if(panMouse == PAN_TUNE)
		{
			// relative: pointer movement x speed (height of the pointer), on the 10 Hz grid
			int dx = evX(event) - panLastPx;
			panLastPx = evX(event);
			panTuneAccHz += dx*panTuneHzPerPx(MovePosY);
			int hz = snapFilterHz(qRound(panTuneAccHz), PAN_TUNE_GRID_HZ);
			if(fabs(hz - panTuneAccHz) > PAN_TUNE_GRID_HZ)
				panTuneAccHz = hz;			// at a limit: no wind-up
			if(rx2Active())
				setFilter2Hz(hz);
			else
			{
				sFreqFilter1 = hz;
				dFreqFilter1 = 0;
				sFilter = hz*2.0/SampleRate;
				dFilter = 0.0;
			}
		}
		else
			panDragToX(MovePosX);
		isUpdate = true;
		return;
	}
	float tmpD = 0.0;
	int tmp;
	int h = height();
	if(ruleClickPending)
	{
		// still a click while the pointer stays within RULE_CLICK_PX of the press point
		if((posMove - posPress).manhattanLength() <= RULE_CLICK_PX)
			return;
		ruleClickPending = false;	// a drag: the old action of the scale
	}
	if(event->buttons() & Qt::LeftButton)
	{
		isUpdate = true;
		switch(Object)
		{
		case ZOOMER:
			// the triangle retunes the panorama directly, at the same rate at every zoom: the fastest
			// one it had before, at a 48 kHz wide panorama (before: through the zoom pivot - nothing
			// moved at the widest zoom). The receivers keep their frequencies.
			if(LockScreen || LockGrid)
				break;
			if(ActionObject != ZOOMER_PRESS)
				zoomerBaseDds = sFreqDDS + dFreqDDS;
			ActionObject = ZOOMER_PRESS;
			zoomerDragX = qBound(-1.0, MovePosX - PresPosX, 1.0);
			{
				const double hzPerUnit = SampleRate/2.0*(1.0 - 48000.0/SampleRate);
				retuneKeepRx(zoomerBaseDds - qRound(zoomerDragX*hzPerUnit));
			}
			break;
		case RULE:
			ActionObject = PRESS_LEFT_RULE;
			tmp = qRound((1-posRule)*h/2);
			if((sPosRule+dPosRule) > tmp)
			{
				sPosRule = tmp;
				dPosRule = 0;
			}
			dPosRule = posMove.y() - posPress.y();
			if((sPosRule+dPosRule) < 40)
				dPosRule = 40 - sPosRule;
			else if((sPosRule+dPosRule) > (h-RULE_HEIGH))
				dPosRule = (h-RULE_HEIGH) - sPosRule;
			posRule = 1.0f - (sPosRule+dPosRule)*2.0f/h;
			PosYNum = oy2_5/(1.0-posRule)*SaveLenDbmY;
			//
			SetStepDbm();
			break;
		case WATERFALL:
		case GRID:
			if(leftHanded())
			{
				IsMoveGrid = false;
				if(LockScreen | LockGrid)
					return;
				ActionObject = PRESS_LEFT_GRID;
				dFilter2 = (MovePosX2 - PresPosX2)/(sScaleRuleX + dScaleRuleX);
				if(evX(event) > width()-1)
				{
					int x = evGlobalPos(event).x() - width();
					freqStart -= width();
					cursor.setPos(x, evGlobalPos(event).y());
					PresPosX = -1.0;
					sDDSFreq = sDDSFreq + dDDSFreq;
					if(IsFilter2 || TxVfo==1)
					{
						sFilter2 += dDDSFreq;
						dFilter2 = 0;
					}
					dDDSFreq = 0;
					return;
				}
				else if(evX(event) < 1)
				{
					int x = evGlobalPos(event).x() + width();
					freqStart += width();
					cursor.setPos(x, evGlobalPos(event).y());
					PresPosX = 1.0;
					sDDSFreq = sDDSFreq + dDDSFreq;
					if(IsFilter2 || TxVfo==1)
					{
						sFilter2 += dDDSFreq;
						dFilter2 = 0;
					}
					dDDSFreq = 0;
					return;
				}
				dDDSFreq = (MovePosX - PresPosX)/(sScaleRuleX + dScaleRuleX);
				sFreqDDS = qRound((sDDSFreq)*SampleRate/2.0);
				sFreqDDS = snapDdsHz(sFreqDDS);		// receiver frequency on the Step grid
				sDDSFreq = sFreqDDS*2.0/SampleRate;
				dFreqDDS = qRound(dDDSFreq*SampleRate/2.0);
				dFreqDDS = roundToStep(dFreqDDS, tuneStepHz());
				dDDSFreq = dFreqDDS*2.0/SampleRate;
				{
					int t = clampDdsHz(sFreqDDS + dFreqDDS);	// centre 0 .. 35 MHz
					if(t != sFreqDDS + dFreqDDS)
					{
						dFreqDDS = t - sFreqDDS;
						dDDSFreq = dFreqDDS*2.0/SampleRate;
					}
				}
				if(bandNum == BAND2M)
				{
					double limLow = -(BPF2_START)*2.0/SampleRate;
					double limHig = -(BPF2_END - SampleRate)*2.0/SampleRate;

					if((sDDSFreq + dDDSFreq) > limLow)
					{
						dDDSFreq = limLow - sDDSFreq;
						sFreqDDS = -BPF2_START;
						dFreqDDS = 0;
					}
					else if((sDDSFreq + dDDSFreq) < limHig)
					{
						dDDSFreq = limHig - sDDSFreq;
						sFreqDDS = -BPF2_END+SampleRate;
						dFreqDDS = 0;
					}
				}
				else if(bandNum == BAND07M)
				{
					double limLow = -(BPF07_START)*2.0/SampleRate;
					double limHig = -(BPF07_END - SampleRate)*2.0/SampleRate;

					if((sDDSFreq + dDDSFreq) > limLow)
					{
						dDDSFreq = limLow - sDDSFreq;
						sFreqDDS = -BPF07_START;
						dFreqDDS = 0;
					}
					else if((sDDSFreq + dDDSFreq) < limHig)
					{
						dDDSFreq = limHig - sDDSFreq;
						sFreqDDS = -BPF07_END+SampleRate;
						dFreqDDS = 0;
					}
				}
				if(IsFilter2 || TxVfo==1)
				{
					dFilter2 = dDDSFreq;
					// (the second receiver stays on outside the band scope)
				}
				if(!pPanOpt->ui.chbAverange->isChecked())
				{
					IsChangedFilter = true;
					TimerChangedFilter.start(200);
				}
				IsGridChanged = true;
			}
			else
			{
				if(LockScreen | LockGrid)
					return;
				ActionObject = PRESS_RIGHT_GRID;
			}
			if(!TimerMousePos.isActive())
				TimerMousePos.start(1);
			break;
		case PITCH:
		case MAIN_FILTER:
			if(LockScreen)
				return;
			if(LockFilter)
				return;
			ActionObject = PRESS_LEFT_CF;
			if(!isRitOn)
			{
				// pixel by pixel while dragged (receiver 0 .. 35 MHz); the Step grid on the release
				dFilter = (MovePosX - PresPosX)/(sScaleRuleX + dScaleRuleX);
				dFreqFilter1 = qRound(dFilter*SampleRate/2.0);
				dFreqFilter1 = snapFilterHz(sFreqFilter1 + dFreqFilter1, 1) - sFreqFilter1;
				dFilter = dFreqFilter1*2.0/SampleRate;
				if(sFilter + dFilter > 1.0)
				{
					dFilter = 1.0 - sFilter;
					dFreqFilter1 = SampleRate/2 - sFreqFilter1;
				}
				else if(sFilter + dFilter < -1.0)
				{
					dFilter = -1.0 - sFilter;
					dFreqFilter1 = -SampleRate/2 - sFreqFilter1;
				}
			}
			else
			{
				dRit = (MovePosX - PresPosX)/(sScaleRuleX + dScaleRuleX);
				sRitValue = qRound(sRit*SampleRate/2.0);
				if((sRitValue%StepGridHz[numStepGridFilter]) > (StepGridHz[numStepGridFilter]/2))
					sRitValue = sRitValue - sRitValue%StepGridHz[numStepGridFilter] + StepGridHz[numStepGridFilter];
				else
					sRitValue -= sRitValue%StepGridHz[numStepGridFilter];
				sRit = sRitValue*2.0/SampleRate;
				dRitValue = qRound(dRit*SampleRate/2.0);		//
				if((dRitValue%StepGridHz[numStepGridFilter]) > (StepGridHz[numStepGridFilter]/2))
					dRitValue = dRitValue - (dRitValue%StepGridHz[numStepGridFilter]) + StepGridHz[numStepGridFilter];
				else
					dRitValue = dRitValue - (dRitValue%StepGridHz[numStepGridFilter]);
				dRit = dRitValue*2.0/SampleRate;
				float tmpLim = RIT_LIMIT*2.0f/SampleRate;
				if((sRit + dRit) > tmpLim)
				{
					dRit = tmpLim - sRit;
					dRitValue = RIT_LIMIT - sRitValue;
				}
				else if((sRit + dRit) < -tmpLim)
				{
					dRit = -tmpLim - sRit;
					dRitValue = -RIT_LIMIT - sRitValue;
				}
				if((sRit + dRit) > 1.0)
				{
					dRit = 1.0 - sRit;
					dRitValue = SampleRate/2 - sRitValue;
				}
				else if((sRit + dRit) < -1.0)
				{
					dRit = -1.0 - sRit;
					dRitValue = SampleRate/2 - sRitValue;
				}
			}
			StepMoveGrid = 0.0;
			break;
		case PITCH2:
		case MAIN_FILTER2:
			if(LockScreen | LockFilter)
				return;
			ActionObject = PRESS_LEFT_CF2;
			if(IsFilter2)
			{
				dFilter2 = (MovePosX - PresPosX)/(sScaleRuleX + dScaleRuleX);

				if(TxVfo == 0)
				{
					if(sFilter2 + dFilter2 > 1.0)
						dFilter2 = 1.0 - sFilter2;
					else if(sFilter2 + dFilter2 < -1.0)
						dFilter2 = -1.0 - sFilter2;
				}
			}
			StepMoveGrid = 0.0;
			break;
		case BAND_FILTER:
			if(LockScreen | LockFilter)
				return;
			ActionObject = PRESS_LEFT_BF;
			if(!isRitOn)
			{
				// pixel by pixel while dragged (receiver 0 .. 35 MHz); the Step grid on the release
				dFilter = (MovePosX - PresPosX)/(sScaleRuleX + dScaleRuleX);
				dFreqFilter1 = qRound(dFilter*SampleRate/2.0);
				dFreqFilter1 = snapFilterHz(sFreqFilter1 + dFreqFilter1, 1) - sFreqFilter1;
				dFilter = dFreqFilter1*2.0/SampleRate;
				if(sFilter + dFilter > 1.0)
				{
					dFilter = 1.0 - sFilter;
					dFreqFilter1 = SampleRate/2 - sFreqFilter1;
				}
				else if(sFilter + dFilter < -1.0)
				{
					dFilter = -1.0 - sFilter;
					dFreqFilter1 = -SampleRate/2 - sFreqFilter1;
				}
			}
			else
			{
				dRit = (MovePosX - PresPosX)/(sScaleRuleX + dScaleRuleX);
				sRitValue = qRound(sRit*SampleRate/2.0);
				if((sRitValue%StepGridHz[numStepGridFilter]) > (StepGridHz[numStepGridFilter]/2))
					sRitValue = sRitValue - sRitValue%StepGridHz[numStepGridFilter] + StepGridHz[numStepGridFilter];
				else
					sRitValue -= sRitValue%StepGridHz[numStepGridFilter];
				sRit = sRitValue*2.0/SampleRate;
				dRitValue = qRound(dRit*SampleRate/2.0);
				if((dRitValue%StepGridHz[numStepGridFilter]) > (StepGridHz[numStepGridFilter]/2))
					dRitValue = dRitValue - (dRitValue%StepGridHz[numStepGridFilter]) + StepGridHz[numStepGridFilter];
				else
					dRitValue = dRitValue - (dRitValue%StepGridHz[numStepGridFilter]);
				dRit = dRitValue*2.0/SampleRate;
				float tmpLim = RIT_LIMIT*2.0f/SampleRate;
				if((sRit + dRit) > tmpLim)
				{
					dRit = tmpLim - sRit;
					dRitValue = RIT_LIMIT - sRitValue;
				}
				else if((sRit + dRit) < -tmpLim)
				{
					dRit = -tmpLim - sRit;
					dRitValue = -RIT_LIMIT - sRitValue;
				}
				if((sRit + dRit) > 1.0)
				{
					dRit = 1.0 - sRit;
					dRitValue = SampleRate/2 - sRitValue;
				}
				else if((sRit + dRit) < -1.0)
				{
					dRit = -1.0 - sRit;
					dRitValue = SampleRate/2 - sRitValue;
				}
			}
			IsPressFilterEdges = true;
			StepMoveGrid = 0.0;
			break;
		case BAND_FILTER2:
			if(LockScreen)
				return;
			if(LockFilter)
				return;
			ActionObject = PRESS_LEFT_BF2;
			dFilter2 = (MovePosX - PresPosX)/(sScaleRuleX + dScaleRuleX);

			if(TxVfo == 0)
			{
				if(sFilter2 + dFilter2 > 1.0)
					dFilter2 = 1.0 - sFilter2;
				else if(sFilter2 + dFilter2 < -1.0)
					dFilter2 = -1.0 - sFilter2;
			}
			IsPressFilterEdges2 = true;
			StepMoveGrid = 0.0;
			break;
		case LEFT_BAND:
			if(LockScreen)
				return;
			if(LockBand)
				return;
			ActionObject = PRESS_LEFT_BF_LEFT;
			dBandPassLow = (MovePosX - PresPosX)/(sScaleRuleX + dScaleRuleX);
			if(sBandPassLow + dBandPassLow > sBandPassHigh)
				dBandPassLow = sBandPassHigh - sBandPassLow;
			else if(sBandPassLow + dBandPassLow < LimitMinLowBand)
				dBandPassLow = LimitMinLowBand - sBandPassLow;
			if(Mode==AM || Mode==FMN || Mode==DSB || Mode==SAM)
			{
				// symmetric modes: both edges move together, whichever is dragged
				if(sBandPassLow + dBandPassLow > 0)
					dBandPassLow = -sBandPassLow;
				if(sBandPassLow + dBandPassLow < -LimitMaxHighBand)
					dBandPassLow = -LimitMaxHighBand - sBandPassLow;
				sBandPassHigh = -sBandPassLow;
				dBandPassHigh = -dBandPassLow;
			}
			IsPressFilterEdges = true;
			StepMoveGrid = 0.0;
			break;
		case LEFT_BAND2:
			if(LockScreen)
				return;
			if(LockBand)
				return;
			ActionObject = PRESS_LEFT_BF_LEFT;
			dBandPassLow2 = (MovePosX - PresPosX)/(sScaleRuleX + dScaleRuleX);
			if(sBandPassLow2 + dBandPassLow2 > sBandPassHigh2)
				dBandPassLow2 = sBandPassHigh2 - sBandPassLow2;
			else if(sBandPassLow2 + dBandPassLow2 < LimitMinLowBand)
				dBandPassLow2 = LimitMinLowBand - sBandPassLow2;
			if(Mode2==AM || Mode2==FMN || Mode2==DSB || Mode2==SAM)
			{
				// symmetric modes: both edges move together, whichever is dragged
				if(sBandPassLow2 + dBandPassLow2 > 0)
					dBandPassLow2 = -sBandPassLow2;
				if(sBandPassLow2 + dBandPassLow2 < -LimitMaxHighBand)
					dBandPassLow2 = -LimitMaxHighBand - sBandPassLow2;
				sBandPassHigh2 = -sBandPassLow2;
				dBandPassHigh2 = -dBandPassLow2;
			}
			IsPressFilterEdges2 = true;
			StepMoveGrid = 0.0;

			break;
		case RIGHT_BAND:
			if(LockScreen)
				return;
			if(LockBand)
				return;
			ActionObject = PRESS_LEFT_BF_RIGHT;
			dBandPassHigh = (MovePosX - PresPosX)/(sScaleRuleX + dScaleRuleX);
			if(sBandPassHigh + dBandPassHigh > LimitMaxHighBand)
				dBandPassHigh = LimitMaxHighBand - sBandPassHigh;
			else if(sBandPassHigh + dBandPassHigh < sBandPassLow)
				dBandPassHigh = sBandPassLow - sBandPassHigh;
			if(Mode==AM || Mode==FMN || Mode==DSB || Mode==SAM)
			{
				// symmetric modes: both edges move together, whichever is dragged
				if(sBandPassHigh + dBandPassHigh < 0)
					dBandPassHigh = -sBandPassHigh;
				if(sBandPassHigh + dBandPassHigh > -LimitMinLowBand)
					dBandPassHigh = -LimitMinLowBand - sBandPassHigh;
				sBandPassLow = -sBandPassHigh;
				dBandPassLow = -dBandPassHigh;
			}
			IsPressFilterEdges = true;
			StepMoveGrid = 0.0;
			break;
		case RIGHT_BAND2:
			if(LockScreen)
				return;
			if(LockBand)
				return;
			ActionObject = PRESS_LEFT_BF_RIGHT;
			dBandPassHigh2 = (MovePosX - PresPosX)/(sScaleRuleX + dScaleRuleX);
			if(sBandPassHigh2 + dBandPassHigh2 > LimitMaxHighBand)
				dBandPassHigh2 = LimitMaxHighBand - sBandPassHigh2;
			else if(sBandPassHigh2 + dBandPassHigh2 < sBandPassLow2)
				dBandPassHigh2 = sBandPassLow2 - sBandPassHigh2;
			if(Mode2==AM || Mode2==FMN || Mode2==DSB || Mode2==SAM)
			{
				// symmetric modes: both edges move together, whichever is dragged
				if(sBandPassHigh2 + dBandPassHigh2 < 0)
					dBandPassHigh2 = -sBandPassHigh2;
				if(sBandPassHigh2 + dBandPassHigh2 > -LimitMinLowBand)
					dBandPassHigh2 = -LimitMinLowBand - sBandPassHigh2;
				sBandPassLow2 = -sBandPassHigh2;
				dBandPassLow2 = -dBandPassHigh2;
			}
			IsPressFilterEdges2 = true;
			StepMoveGrid = 0.0;
			break;
		case DB_PANEL:
			ActionObject = PRESS_LEFT_DBM;
			dOffsetDbm = -(MovePosY - PresPosY)*sLenDbmY/(1.0 - (posRule));
			if(sOffsetDbm+dOffsetDbm < -200)
				dOffsetDbm = -200 - sOffsetDbm;
			else if(sOffsetDbm+dOffsetDbm > 50)
				dOffsetDbm = 50 - sOffsetDbm;
			SaveOffsetDbm = sOffsetDbm + dOffsetDbm;
			levelsFromDrag();
			if(pPanOpt->ui.cbAutoLevel->currentIndex() == ALL_AUTO)
				IsChangedDbmLevel = true;
			break;
		default:
			break;
		}
	}
	else if(event->buttons() & Qt::RightButton)
	{
		isUpdate = true;
		switch(Object)
		{
		case RULE:
			ActionObject = PRESS_RIGHT_RULE;
			if(zoomLocked)
				break;
			// Exponential zoom: dragging across the whole width changes it 256 times
			dScaleRuleX = sScaleRuleX * (exp((MovePosX - PresPosX) * ZOOM_DRAG_K) - 1.0);
			if(sScaleRuleX + dScaleRuleX < qMax(devZoomMin, txFix ? txZoomMin : 1.0))
				dScaleRuleX = qMax(devZoomMin, txFix ? txZoomMin : 1.0) - sScaleRuleX;
			else if(sScaleRuleX + dScaleRuleX > ZOOM_MAX)
				dScaleRuleX = ZOOM_MAX - sScaleRuleX;

			// Zooming in: the point where the button was pressed moves smoothly to the centre
			// (there after ZOOM_ANCHOR_FACTOR). Zooming out: around the centre of the screen.
			// At the starting zoom both give the same picture, so there is no jump.
			{
				double z = sScaleRuleX + dScaleRuleX;
				double z0 = sScaleRuleX;
				double x, sTarget;
				if(z > z0)
				{
					double g = qMin(1.0, log(z/z0)/log(ZOOM_ANCHOR_FACTOR));
					x = zoomAnchorX;
					sTarget = zoomAnchorS * (1.0 - g);
				}
				else
				{
					x = zoomCenterX;
					sTarget = 0.0;
				}
				double pNew;
				// screen x of data x: s = z*x + p*(1 - z)  ->  solve for p
				if(fabs(1.0 - z) < 1e-6)
					pNew = x;
				else
					pNew = (sTarget - z*x)/(1.0 - z);
				pNew = qBound(-1.0, pNew, 1.0);		// the window stays inside the data
				if(txFix)
					pNew = 0.0;		// TX spectrum: the filter (TX frequency) stays in the centre
				dPosZoomPan = pNew - sPosZoomPan;
				emit ChangeZoomPos(sPosZoomPan + dPosZoomPan);
			}
			OffsetNum = (1.1*ox10)/(sScaleRuleX + dScaleRuleX);
			emit ChangeZoom(sScaleRuleX + dScaleRuleX);
			SetStepGrid();
			break;
		case WATERFALL:
		case GRID:
			if(!leftHanded())
			{
				IsMoveGrid = false;
				if(LockScreen | LockGrid)
					return;
				ActionObject = PRESS_LEFT_GRID;
				if(evX(event) > width()-1)
				{
					int x = evGlobalPos(event).x() - width();
					freqStart -= width();

					cursor.setPos(x, evGlobalPos(event).y());
					PresPosX = -1.0;
					sDDSFreq = sDDSFreq + dDDSFreq;
					if(IsFilter2 || TxVfo == 1)
					{
						sFilter2 += dDDSFreq;
						dFilter2 = 0;
					}
					dDDSFreq = 0;
					return;
				}
				else if(evX(event) < 1)
				{
					int x = evGlobalPos(event).x() + width();
					freqStart += width();
					cursor.setPos(x, evGlobalPos(event).y());
					PresPosX = 1.0;
					sDDSFreq = sDDSFreq + dDDSFreq;
					if(IsFilter2 || TxVfo == 1)
					{
						sFilter2 += dDDSFreq;
						dFilter2 = 0;
					}
					dDDSFreq = 0;
					return;
				}
				dDDSFreq = (MovePosX - PresPosX)/(sScaleRuleX + dScaleRuleX);
				sFreqDDS = qRound((sDDSFreq)*SampleRate/2.0);
				sFreqDDS = snapDdsHz(sFreqDDS);		// receiver frequency on the Step grid
				sDDSFreq = sFreqDDS*2.0/SampleRate;
				dFreqDDS = qRound(dDDSFreq*SampleRate/2.0);
				dFreqDDS = roundToStep(dFreqDDS, tuneStepHz());
				dDDSFreq = dFreqDDS*2.0/SampleRate;
				{
					int t = clampDdsHz(sFreqDDS + dFreqDDS);	// centre 0 .. 35 MHz
					if(t != sFreqDDS + dFreqDDS)
					{
						dFreqDDS = t - sFreqDDS;
						dDDSFreq = dFreqDDS*2.0/SampleRate;
					}
				}
				if(IsFilter2 || TxVfo == 1)
				{
					dFilter2 = dDDSFreq;
					// (the second receiver stays on outside the band scope)
				}
				if(bandNum == BAND2M)
				{
					double limLow = -(BPF2_START)*2.0/SampleRate;
					double limHig = -(BPF2_END - SampleRate)*2.0/SampleRate;
					if((sDDSFreq + dDDSFreq) > limLow)
					{
						dDDSFreq = limLow - sDDSFreq;
						sFreqDDS = -BPF2_START;
						dFreqDDS = 0;
					}
					else if((sDDSFreq + dDDSFreq) < limHig)
					{
						dDDSFreq = limHig - sDDSFreq;
						sFreqDDS = -BPF2_END+SampleRate;
						dFreqDDS = 0;
					}
				}
				else if(bandNum == BAND07M)
				{
					double limLow = -(BPF07_START)*2.0/SampleRate;
					double limHig = -(BPF07_END - SampleRate)*2.0/SampleRate;
					if((sDDSFreq + dDDSFreq) > limLow)
					{
						dDDSFreq = limLow - sDDSFreq;
						sFreqDDS = -BPF07_START;
						dFreqDDS = 0;
					}
					else if((sDDSFreq + dDDSFreq) < limHig)
					{
						dDDSFreq = limHig - sDDSFreq;
						sFreqDDS = -BPF07_END+SampleRate;
						dFreqDDS = 0;
					}
				}

				if(!pPanOpt->ui.chbAverange->isChecked())
				{
					IsChangedFilter = true;
					TimerChangedFilter.start(PAN_UPDATE);
				}
				IsGridChanged = true;
				if(pPanOpt->ui.chbGridMoving->isChecked() && !LockGrid)
				{
					if(!TimerMousePos.isActive())
					{
						FirstPos = event->pos();
						TimerMousePos.start(50);
						CntLenMove = 0;
					}
					else
					{
						if(FirstPos == event->pos())
						{
							FirstPos = event->pos();
							CntLenMove = 0;
						}
					}
				}
			}
			else
			{
				if(LockScreen | LockGrid)
					return;

				ActionObject = PRESS_RIGHT_GRID;
			}
			break;
		case MAIN_FILTER:
		case PITCH:
		case BAND_FILTER:
			if(LockScreen | LockFilter | LockGrid)
				return;
			ActionObject = PRESS_LEFT_CF;
			// pixel by pixel while dragged (receiver 0 .. 35 MHz); the Step grid on the release
			dFilter = (MovePosX - PresPosX)/(sScaleRuleX + dScaleRuleX);
			dFreqFilter1 = qRound(dFilter*SampleRate/2.0);
			dFreqFilter1 = snapFilterHz(sFreqFilter1 + dFreqFilter1, 1) - sFreqFilter1;
			dFilter = dFreqFilter1*2.0/SampleRate;
			if(isRitOn)
			{
				tmpD = RIT_LIMIT*2.0/SampleRate;
				if((sFilter + dFilter + tmpD) > 1.0)
				{
					dFilter = 1.0 - sFilter - tmpD;
					dFreqFilter1 = SampleRate/2 - sFreqFilter1 - RIT_LIMIT;
				}
				else if((sFilter + dFilter - tmpD) < -1.0)
				{
					dFilter = -1.0 - sFilter + tmpD;
					dFreqFilter1 = -SampleRate/2 - sFreqFilter1 + RIT_LIMIT;
				}
			}
			else
			{
				if(sFilter + dFilter > 1.0)
				{
					dFilter = 1.0 - sFilter;
					dFreqFilter1 = SampleRate/2 - sFreqFilter1;
				}
				else if(sFilter + dFilter < -1.0)
				{
					dFilter = -1.0 - sFilter;
					dFreqFilter1 = -SampleRate/2 - sFreqFilter1;
				}
			}
			dFreqDDS = dFreqFilter1;
			dDDSFreq = dFreqDDS*2.0/SampleRate;
			if(bandNum == BAND2M)
			{
				double limLow = -(BPF2_START)*2.0/SampleRate;
				double limHig = -(BPF2_END - SampleRate)*2.0/SampleRate;

				if((sDDSFreq + dDDSFreq) > limLow)
				{
					dDDSFreq = limLow - sDDSFreq;
					sFreqDDS = -BPF2_START;
					dFreqDDS = 0;
				}
				else if((sDDSFreq + dDDSFreq) < limHig)
				{
					dDDSFreq = limHig - sDDSFreq;
					sFreqDDS = -BPF2_END+SampleRate;
					dFreqDDS = 0;
				}
			}
			else if(bandNum == BAND07M)
			{
				double limLow = -(BPF07_START)*2.0/SampleRate;
				double limHig = -(BPF07_END - SampleRate)*2.0/SampleRate;

				if((sDDSFreq + dDDSFreq) > limLow)
				{
					dDDSFreq = limLow - sDDSFreq;
					sFreqDDS = -BPF07_START;
					dFreqDDS = 0;
				}
				else if((sDDSFreq + dDDSFreq) < limHig)
				{
					dDDSFreq = limHig - sDDSFreq;
					sFreqDDS = -BPF07_END+SampleRate;
					dFreqDDS = 0;
				}
			}
			break;
		// the filter edges: left button only (the right-button symmetric drag was removed;
		// the symmetric modes are symmetric with the left button)
		case DB_PANEL:
			ActionObject = PRESS_RIGHT_DBM;
			dLenDbmY = -(MovePosY - PresPosY)*200;
			if(sLenDbmY + dLenDbmY < 10)
				dLenDbmY = 10 - sLenDbmY;
			else if(sLenDbmY + dLenDbmY > 200.0)
				dLenDbmY = 200.0 - sLenDbmY;

			SaveLenDbmY = sLenDbmY + dLenDbmY;
			PosYNum = oy2_5/(1.0-posRule)*SaveLenDbmY;
			SetStepDbm();
			levelsFromDrag();
			if(pPanOpt->ui.cbAutoLevel->currentIndex() == ALL_AUTO || pPanOpt->ui.cbAutoLevel->currentIndex() == WATERFALL_AUTO)
				IsChangedDbmLevel = true;
			break;
		default:
			break;
		}
	}
	isUpdate = true;
}
void Panarama::mouseReleaseEvent(QMouseEvent *event)
{
	if(spotPress)
	{
		spotPress = false;		// the press was on a spot box: nothing more
		ActionObject = UNPRESSED;
		isUpdate = true;
		return;
	}
	ReleasePos = event->pos();
	if(ruleClickPending)
	{
		ruleClickPending = false;
		if(event->button() == Qt::LeftButton && ruleClickTimer.elapsed() <= RULE_CLICK_MS
			&& (event->pos() - posPress).manhattanLength() <= RULE_CLICK_PX
			&& TRxMode != TX && !txFix)		// transmission: no retuning by the scale
		{
			if(ruleClickObj == ZOOMER)
				zoomerClick();
			else
				ruleClickToX(evX(event)*ScaleWindowX - 1.0);
			autoStepFreq = 0;
			IsMoveGrid = false;
			StepMoveGrid = 0.0;
			ActionObject = UNPRESSED;
			isUpdate = true;
			return;
		}
	}
	if(panMouse != PAN_NONE)
	{
		if(panMouse == PAN_TUNE)
		{
			// on the release the receiver goes to the Step grid (during the drag: 10 Hz)
			if(rx2Active())
				setFilter2Hz(snapFilterHz(filter2Hz()));
			else
			{
				sFreqFilter1 = snapFilterHz(sFreqFilter1 + dFreqFilter1);
				dFreqFilter1 = 0;
				sFilter = sFreqFilter1*2.0/SampleRate;
				dFilter = 0.0;
			}
		}
		panMouse = PAN_NONE;
		ActionObject = UNPRESSED;
		autoStepFreq = 0;
		isUpdate = true;
		return;
	}
	const bool zoomerDrag = (ActionObject == ZOOMER_PRESS);
	const bool filterDrag = (ActionObject == PRESS_LEFT_CF || ActionObject == PRESS_RIGHT_CF
		|| ActionObject == PRESS_LEFT_BF) && !isRitOn;
	if(pPanOpt->ui.chbGridMoving->isChecked() && !LockGrid)
	{
		freqEnd = evX(event);
		timeEnd = gridTimer.getMilliSeconds();

		autoStepFreq = (15*(freqEnd*SampleRate/width() - freqStart*SampleRate/width())/(timeEnd - timeStart))/(sScaleRuleX);
		if((qAbs(autoStepFreq) < 25) || (timeEnd > 300))
			autoStepFreq = 0;
	}
	else
		autoStepFreq = 0;
	freqEnd = freqStart;

	if(IsGridChanged)
	{
		IsMoveGrid = true;
		IsGridChanged = false;
	}
	sScaleRuleX += dScaleRuleX;
	dScaleRuleX = 0;
	sPosRule += dPosRule;
	dPosRule = 0;
	sPosZoomPan += dPosZoomPan;
	dPosZoomPan = 0.0;
	if(zoomerDrag)
		zoomerDragX = 0.0;		// the triangle back to the centre (the panorama was retuned while dragging)
	IsPressFilterEdges = false;
	IsPressFilterEdges2 = false;
	sRuleYPos += dRuleYPos;
	dRuleYPos = 0.0;
	pPanOpt->PanOption.RulePosY = (float)sRuleYPos;
	sDDSFreq += dDDSFreq;
	dDDSFreq = 0.0;
	sFreqDDS += dFreqDDS;
	dFreqDDS = 0;
	sFilter += dFilter;
	dFilter = 0;
	sFilter2 += dFilter2;
	dFilter2 = 0;
	sFreqFilter1 += dFreqFilter1;
	dFreqFilter1 = 0;
	if(filterDrag)
	{
		// the filter was dragged pixel by pixel: the receiver frequency to the Step grid
		sFreqFilter1 = snapFilterHz(sFreqFilter1);
		sFilter = sFreqFilter1*2.0/SampleRate;
		dFilter = 0.0;
	}
	sBandPassLow += dBandPassLow;
	dBandPassLow = 0.0;
	sBandPassHigh += dBandPassHigh;
	dBandPassHigh = 0.0;
	sBandPassLow2 += dBandPassLow2;
	dBandPassLow2 = 0.0;
	sBandPassHigh2 += dBandPassHigh2;
	dBandPassHigh2 = 0.0;
	sRit += dRit;
	dRit = 0.0f;
	sRitValue += dRitValue;
	dRitValue = 0;
	// the stored levels already follow the drag of the dB scale (levelsFromDrag)
	sOffsetDbm += dOffsetDbm;
	dOffsetDbm = 0.0;
	sLenDbmY += dLenDbmY;
	dLenDbmY = 0.0;
	pPanOpt->PanOption.OffsetDbm = dOffsetDbm + sOffsetDbm;
	pPanOpt->PanOption.LenDbm = dLenDbmY + sLenDbmY;
	ActionObject = UNPRESSED;
	isUpdate = true;
}
void Panarama::timerEvent(QTimerEvent *event)
{
	HEAP_CHECK("Panorama timer", 50);
	releaseDeviceFrames();				// device frame due on this tick -> isUpdate
	HEAP_CHECK("Panorama frame applied", 50);
	// 3D panorama: a new picture from the worker -> redraw; Stacked: every tick (its rows
	// move to the back continuously)
	if(pan3dOn && pan3dStacked() && pan3dHeightPx() > 0)
		isUpdate = true;
	if(pan3dOn)
	{
		std::vector<unsigned char> img;
		int w = 0, h = 0;
		if(pan3d->takeImage(img, w, h) && w > 0 && h > 0)
		{
			pan3dImg.swap(img);
			pan3dImgW = w;
			pan3dImgH = h;
			pan3dImgNew = true;
			isUpdate = true;
		}
	}
	UpdateLevels();
	bool ssst = false;

	if(pPanOpt->ui.chbGridMoving->isChecked() && !LockGrid)
	{
		sFreqDDS += autoStepFreq;
		sDDSFreq += autoStepFreq*2.0/SampleRate;
		sFilter2 += autoStepFreq*2.0/SampleRate;

		ssst = true;
		int t = clampDdsHz(sFreqDDS);		// centre 0 .. 35 MHz (was: not below 768 kHz)
		if(t != sFreqDDS)
		{
			sFilter2 += (t - sFreqDDS)*2.0/SampleRate;
			sFreqDDS = t;
			sDDSFreq = sFreqDDS*2.0/SampleRate;
			autoStepFreq = 0;
		}
	}
	else
		autoStepFreq = 0;

	if(IsMoveGrid && pPanOpt->ui.chbGridMoving->isChecked())
	{
		if(bandNum == BAND2M)
		{
			double limLow = -(BPF2_START)*2.0/SampleRate;
			double limHig = -(BPF2_END - SampleRate)*2.0/SampleRate;

			if((sDDSFreq + dDDSFreq) > limLow)
			{
				dDDSFreq = limLow - sDDSFreq;
				sFreqDDS = -BPF2_START;
				dFreqDDS = 0;
			}
			else if((sDDSFreq + dDDSFreq) < limHig)
			{
				dDDSFreq = limHig - sDDSFreq;
				sFreqDDS = -BPF2_END+SampleRate;
				dFreqDDS = 0;
			}
		}
		else if(bandNum == BAND07M)
		{
			double limLow = -(BPF07_START)*2.0/SampleRate;
			double limHig = -(BPF07_END - SampleRate)*2.0/SampleRate;

			if((sDDSFreq + dDDSFreq) > limLow)
			{
				dDDSFreq = limLow - sDDSFreq;
				sFreqDDS = -BPF07_START;
				dFreqDDS = 0;
			}
			else if((sDDSFreq + dDDSFreq) < limHig)
			{
				dDDSFreq = limHig - sDDSFreq;
				sFreqDDS = -BPF07_END+SampleRate;
				dFreqDDS = 0;
			}
		}
		if(IsFilter2 || TxVfo==1)
		{
			sFilter2 += StepMoveGrid;
			// (the second receiver is independent of the panorama span: it is not switched off
			//  when it leaves the band scope)
		}

		if(pPanOpt->ui.chbGridSlowDown->isChecked())
		{
			StepMoveGrid *= pPanOpt->ui.slLevelSlowdown->value()*0.0001;
			if(StepMoveGrid < 50*2.0/SampleRate && StepMoveGrid > -50*2.0/SampleRate)
				StepMoveGrid = 0.0;
		}
	}
	else
		StepMoveGrid = 0.0;
	// Waterfall lines of the current device frame are spread over time: redraw when one is due;
	// redraw on every tick while the waterfall slides (smooth scrolling)
	if(wfLinesPending() || wfScrollShift() > 0.0)
		isUpdate = true;

	// Reduce 4096 bins to one point per pixel (max in each pixel). Only when the picture
	// will be redrawn: new spectrum frame (~10/s), zoom, pan, retune, mouse (all set isUpdate).
	if(isUpdate && spectrumFramePeriod > 0)
		updateDeviceSpectrum();			// device frames: composed per screen pixel
	else if(isUpdate)
	{
		double Step1 = (2.0/width())/(sScaleRuleX + dScaleRuleX);
		double Step2 = 2.0/4096.0;
		double Begin1 = -1.0;
		double Begin2 = -1.0;
		if(Step1 < Step2)
			Step1 = Step2;
		int  k = 0;
		for(int i = 0; i < 4096; k++, Begin1 += Step1)
		{
			double tmpData = pBuff[i];
			int Cnt = 0;
			while(Begin2 <= Begin1)
			{
				if(tmpData < pBuff[i])
					tmpData = pBuff[i];
				i++;
				Cnt++;
				Begin2 += Step2;
			}
			pSpBuff[k] = tmpData;
		}
		SizeSpBuff = k;
		Step = 2.0/SizeSpBuff;
	}

	if((TrxCnt>TX_TO_RX_TIME && TRxMode==RX && IsMoveUpdate) || autoLevelsInTx())
	{
		if((spectrumFramePeriod > 0 || pPanOpt->ui.cbAutoLevel->currentIndex() != MULTIHAND) && (!TimerAutosetDbm.isActive()))
			TimerAutosetDbm.start(PAN_UPDATE);
	}
	if(isUpdate)
	{
		updateGL();
		isUpdate = false;
	}
	else if(wfRhi && spectrumFramePeriod > 0 && wfRhi->gliding())
		updateCustom();				// the waterfall glides: the same frame with the new scroll

	if(ssst)
		isUpdate = true;
}
void Panarama::wheelEvent(QWheelEvent *event)
{
	int k = 0;
	k = event->angleDelta().y();
	if(txFix || TRxMode == TX)
		return;				// transmission: no tuning, no moving
	// the second receiver is the active one: the wheel over the spectrum, the waterfall or any
	// filter tunes it (VFO B) by the wheel step, on the step grid; the panorama stays
	if(rx2Active() && k != 0 &&
	   (LastPosObject == GRID || LastPosObject == WATERFALL || LastPosObject == MAIN_FILTER || LastPosObject == BAND_FILTER ||
		LastPosObject == MAIN_FILTER2 || LastPosObject == BAND_FILTER2 || LastPosObject == PITCH || LastPosObject == PITCH2))
	{
		if(LockFilter || LockGrid)
			return;
		int step = wheelStepHz();
		setFilter2Hz(snapFilterHz(filter2Hz() + (k > 0 ? step : -step), step));
		return;
	}
	if(k > 0)
	{
		if(LastPosObject == GRID || LastPosObject == WATERFALL)
		{
			if(!LockGrid)
            {
                if(pPanOpt->ui.chbWheelChangeFilter->isChecked())
                {
                    SetFilter(snapFilterHz(GetFilter() + wheelStepHz(), wheelStepHz()));
                }
                else
                {
                    emit ChangeWheelHz(wheelStepHz());
                }
            }
		}
		else if(LastPosObject == MAIN_FILTER || LastPosObject == BAND_FILTER)
		{
			if(LockFilter || LockBand)
				return;
			if(isRitOn)
			{
				sRitValue += StepGridHz[numStepGridFilter];
				sRit = sRitValue*2.0/SampleRate;
				float tmpLim = RIT_LIMIT*2.0f/SampleRate;
				if((sRit + dRit) > tmpLim)
				{
					dRit = tmpLim - sRit;
					dRitValue = RIT_LIMIT - sRitValue;
				}
				else if((sRit + dRit) < -tmpLim)
				{
					dRit = -tmpLim - sRit;
					dRitValue = -RIT_LIMIT - sRitValue;
				}
				if((sRit + dRit) > 1.0)
				{
					dRit = 1.0 - sRit;
					dRitValue = SampleRate/2 - sRitValue;
				}
				else if((sRit + dRit) < -1.0)
				{
					dRit = -1.0 - sRit;
					dRitValue = SampleRate/2 - sRitValue;
				}
			}
			else
			{
				sFreqFilter1 = snapFilterHz(sFreqFilter1 + wheelStepHz(), wheelStepHz());
				sFilter = sFreqFilter1*2.0/SampleRate;
			}
		}
		else if(LastPosObject == MAIN_FILTER2 || LastPosObject == BAND_FILTER2)
		{
			if(LockFilter || LockBand)
				return;
			sFilter2 += ScaleWindowX/(sScaleRuleX + dScaleRuleX);
		}
	}
	if(k < 0)
	{
		if(LastPosObject == GRID || LastPosObject == WATERFALL)
		{
			if(!LockGrid)
            {
                if(pPanOpt->ui.chbWheelChangeFilter->isChecked())
                {
                    SetFilter(snapFilterHz(GetFilter() - wheelStepHz(), wheelStepHz()));
                }
                else
                {
                    emit ChangeWheelHz(-wheelStepHz());
                }
            }
		}
		else if(LastPosObject == MAIN_FILTER || LastPosObject == BAND_FILTER)
		{
			if(LockFilter || LockBand)
				return;
			if(isRitOn)
			{
				sRitValue -= StepGridHz[numStepGridFilter];
				sRit = sRitValue*2.0/SampleRate;
				float tmpLim = RIT_LIMIT*2.0f/SampleRate;
				if((sRit + dRit) > tmpLim)
				{
					dRit = tmpLim - sRit;
					dRitValue = RIT_LIMIT - sRitValue;
				}
				else if((sRit + dRit) < -tmpLim)
				{
					dRit = -tmpLim - sRit;
					dRitValue = -RIT_LIMIT - sRitValue;
				}
				if((sRit + dRit) > 1.0)
				{
					dRit = 1.0 - sRit;
					dRitValue = SampleRate/2 - sRitValue;
				}
				else if((sRit + dRit) < -1.0)
				{
					dRit = -1.0 - sRit;
					dRitValue = SampleRate/2 - sRitValue;
				}
			}
			else
			{
				sFreqFilter1 = snapFilterHz(sFreqFilter1 - wheelStepHz(), wheelStepHz());
				sFilter = sFreqFilter1*2.0/SampleRate;
			}
		}
		else if(LastPosObject == MAIN_FILTER2 || LastPosObject == BAND_FILTER2)
		{
			if(LockFilter || LockBand)
				return;
			sFilter2 -= ScaleWindowX/(sScaleRuleX + dScaleRuleX);
		}
	}
	event->accept();
}
void Panarama::enterEvent(QEnterEvent *event)
{
	setMouseTracking(true);
	IsWindow = true;
	isUpdate = true;
}
void Panarama::leaveEvent(QEvent *event)
{
	if(spotHover >= 0)
	{
		spotHover = -1;
		QToolTip::hideText();
	}
	setMouseTracking(false);
	IsWindow = false;
	isUpdate = true;
}

int Panarama::faceAtPosition(const QPoint &pos)
{
	if(dbExternal)
		return (int)DB_PANEL;			// v335: from the dB scale widget
	// The frequency scale (a 20 px strip) and its triangle: by the geometry in pixels, not by
	// the GL picking - the picking could miss the thin strip and the pointer "jumped" over it.
	// Same shapes as DrawRule / DrawZoomer, with a 1 px margin above and below.
	if(ScaleWindowX > 0.0 && ScaleWindowY > 0.0)
	{
		double x = pos.x()*ScaleWindowX - 1.0;
		double y = 1.0 - pos.y()*ScaleWindowY;
		if(y <= posRule + ScaleWindowY && y >= posRule - lenRule - ScaleWindowY)
		{
			double triX = (ActionObject == ZOOMER_PRESS) ? zoomerDragX : 0.0;
			double depth = (y > posRule) ? 0.0 : (posRule - y)/(1.5*oy10);	// 0 at the tip .. 1 at the base
			if(depth <= 1.0 && fabs(x - triX) <= ox10*depth + ScaleWindowX)
				return (int)ZOOMER;
			return (int)RULE;
		}
	}
	// The objects of the panorama by their geometry (as AetherSDR hit-tests in widget pixels):
	// the same shapes, the same order and the same 3 x 3 pixel box around the pointer as the
	// old OpenGL selection mode (the first object in the drawing order that the box touches).
	if(width() <= 0 || height() <= 0)
		return -1;
	const double W = width(), H = height();
	const double wx = pos.x(), wy = H - 1.0 - pos.y();			// window coordinates, y up
	const double bx0 = (wx - 1.5)/W*2.0 - 1.0, bx1 = (wx + 1.5)/W*2.0 - 1.0;
	const double by0 = (wy - 1.5)/H*2.0 - 1.0, by1 = (wy + 1.5)/H*2.0 - 1.0;
	// a segment and the box (Liang-Barsky), a rectangle and the box, a triangle and the box
	auto seg = [&](double ax, double ay, double bx, double by) {
		double t0 = 0.0, t1 = 1.0;
		const double dx = bx - ax, dy = by - ay;
		const double p[4] = { -dx, dx, -dy, dy };
		const double q[4] = { ax - bx0, bx1 - ax, ay - by0, by1 - ay };
		for(int k = 0; k < 4; k++)
		{
			if(fabs(p[k]) < 1e-15)
			{
				if(q[k] < 0.0)
					return false;
				continue;
			}
			const double t = q[k]/p[k];
			if(p[k] < 0.0) { if(t > t1) return false; if(t > t0) t0 = t; }
			else           { if(t < t0) return false; if(t < t1) t1 = t; }
		}
		return t0 <= t1;
	};
	auto rect = [&](double xa, double xb, double ya, double yb) {
		return qMax(xa, xb) >= bx0 && qMin(xa, xb) <= bx1 && qMax(ya, yb) >= by0 && qMin(ya, yb) <= by1;
	};
	auto tri = [&](double ax, double ay, double bx, double by, double cx, double cy) {
		if(seg(ax, ay, bx, by) || seg(bx, by, cx, cy) || seg(cx, cy, ax, ay))
			return true;
		const double mx = (bx0 + bx1)/2.0, my = (by0 + by1)/2.0;	// the box inside the triangle
		const double s1 = (bx - ax)*(my - ay) - (by - ay)*(mx - ax);
		const double s2 = (cx - bx)*(my - by) - (cy - by)*(mx - bx);
		const double s3 = (ax - cx)*(my - cy) - (ay - cy)*(mx - cx);
		return (s1 >= 0 && s2 >= 0 && s3 >= 0) || (s1 <= 0 && s2 <= 0 && s3 <= 0);
	};

	const float tmpX2 = sPosZoomPan + dPosZoomPan;				// as DrawFilter / the old picking
	const float tmpX3 = posRule;
	float tmpX1 = sFilter + dFilter - sPosZoomPan - dPosZoomPan;
	if(isRitOn)
		tmpX1 += sRit + dRit;
	const float tmpX4 = sFilter2 + dFilter2 - sPosZoomPan - dPosZoomPan;
	const float tmpX5 = sBandPassLow + dBandPassLow;
	const float tmpX6 = sBandPassHigh + dBandPassHigh;
	// the filter area: x = tmpX2 + zoom * u, y = tmpX3 + (1 - tmpX3) * v (v 0 .. 1: the spectrum)
	const double zx = sScaleRuleX + dScaleRuleX, zy = 1.0 - tmpX3;
	auto fx = [&](double u) { return tmpX2 + zx*u; };
	auto fline = [&](double u) { return seg(fx(u), tmpX3, fx(u), tmpX3 + zy); };
	auto fband = [&](double u0, double u1) { return rect(fx(u0), fx(u1), tmpX3, tmpX3 + zy); };

	// the zoom triangle (tied to the screen centre, moves only while it is dragged)
	const float triX = (ActionObject == ZOOMER_PRESS) ? (float)zoomerDragX : 0.0f;
	if(tri(triX - ox10, tmpX3 - 1.5*oy10, triX + ox10, tmpX3 - 1.5*oy10, triX, tmpX3))
		return (int)ZOOMER;
	if(IsDrawFilterEdges)
	{
		if(fline(tmpX1 + tmpX5))
			return (int)LEFT_BAND;
		if(fline(tmpX1 + tmpX6))
			return (int)RIGHT_BAND;
	}
	if(fline(tmpX1))
		return (int)MAIN_FILTER;
	// (v335: the dB panel is the DbScale widget now, not a part of the panorama)
	if(sPich != 0.0 && fline(tmpX1 + sPich))
		return (int)PITCH;
	if(sPich2 != 0.0 && fline(tmpX4 + sPich2))
		return (int)PITCH2;
	if(fband(tmpX1 + tmpX5, tmpX1 + tmpX6))
		return (int)BAND_FILTER;
	if(IsFilter2)
	{
		const float tmpB2L = sBandPassLow2 + dBandPassLow2;		// the second receiver's own filter
		const float tmpB2H = sBandPassHigh2 + dBandPassHigh2;
		if(IsDrawFilterEdges2)
		{
			if(fline(tmpX4 + tmpB2L))
				return (int)LEFT_BAND2;
			if(fline(tmpX4 + tmpB2H))
				return (int)RIGHT_BAND2;
		}
		if(fline(tmpX4))
			return (int)MAIN_FILTER2;
		if(fband(tmpX4 + tmpB2L, tmpX4 + tmpB2H))
			return (int)BAND_FILTER2;
	}
	if(rect(-1.0, 1.0, posRule - lenRule, posRule))
		return (int)RULE;
	if(rect(-1.0, 1.0, tmpX3, 1.0))
		return (int)GRID;
	if(rect(-1.0, 1.0, -1.0, tmpX3))
		return (int)WATERFALL;
	return -1;
}

void Panarama::DrawBackground()
{
	const bool lines = (pPanOpt->ui.cbPanType->currentIndex() == LINES);
	if(pPanOpt->ui.comboBox_2->currentIndex() == SOLID)
	{
		ctx.fillRect(-1.0, posRule, 1.0, 1.0, 0.0,
		             lines ? pPanOpt->pColorSolidLineBack->getColor() : pPanOpt->pColorSolidBack->getColor());
	}
	else if(pPanOpt->ui.comboBox_2->currentIndex() == GRADIENT)
	{
		// the colour at the scale, black at the top
		ctx.fillRectV(-1.0, posRule, lines ? pPanOpt->pColorLineBack->getColor() : pPanOpt->pColorGradBack->getColor(),
		              1.0, 1.0, QColor(0, 0, 0, 255), 0.0);
	}
	else if(pPanOpt->ui.comboBox_2->currentIndex() == IMAGE)
	{
		drawBackgroundImage(pPanOpt->ui.comboBox_3->currentIndex());
		ctx.fillRect(-1.0, posRule, 1.0, 1.0, -0.001, QColor::fromRgbF(0.0, 0.0, 0.0, 0.2));	// darkened a little
	}
}

void Panarama::DrawRule()
{
	// the scale picture under the spectrum (its top at the scale line)
	ctx.texRect(RuleTexture, -1.0, posRule - HeighRule, 1.0, posRule, -0.4, 0.0, 1.0, 1.0, 0.0);

	// the band edge arrows and the band name, in the zoomed frequency coordinates: screen
	// x = zoomX(x)
	const double zs = sScaleRuleX + dScaleRuleX, zt = sPosZoomPan + dPosZoomPan;
	auto zoomX = [zs, zt](double x) { return zt + zs*x; };
	// a picture (its top at y, h < 0: it goes down) in the zoomed coordinates
	auto picture = [&](GLuint tex, double x, double y, double w, double h) {
		ctx.texRect(tex, zoomX(x), y + h, zoomX(x + w), y, -0.2, 0.0, 1.0, 1.0, 0.0);
	};
	auto bandName = [&](double x, const QString &s) {
		band_font->draw(zoomX(x), 1.0 - 1.5*oy10 - bandPlanInset, s, QColor(30, 181, 252, 255));
	};
	float Min;
	float Max;
	int pixelsWide;
	float WidthImgL = pLeftRange->width()*ScaleWindowX/(sScaleRuleX + dScaleRuleX);
	float WidthImgR = pRightRange->width()*ScaleWindowX/(sScaleRuleX + dScaleRuleX);
	float FpixelsWide = 0, Fox20 = ox5/(sScaleRuleX + dScaleRuleX)	/* v335: was (ox30+ox5), the dB panel inside */, Fox5 = ox5/(sScaleRuleX + dScaleRuleX);
	float tmpX1 = -pLeftRange->height()*ScaleWindowY*0.8;
	float tmpX2 = -pRightRange->height()*ScaleWindowY*0.8;
	float tmpX3 = sPosZoomPan + dPosZoomPan;
	float tmpX4 = EndX -WidthImgR - WidthImgL - ox10/(sScaleRuleX + dScaleRuleX);
	float tmpX5 = BeginX + 2*Fox20 + WidthImgR + WidthImgL + ox10/(sScaleRuleX + dScaleRuleX);
	float tmpX6 = BeginX + 2*Fox20 + WidthImgR + WidthImgL + Fox20;
	float tmpX7 = EndX - WidthImgR - WidthImgL - ox10/(sScaleRuleX + dScaleRuleX);
	const double yImg = 1.0 - oy2_5 - bandPlanInset;

	// band-edge arrows and band name: not needed while the band plan strip is shown
	for(int i = 0; i < BAND_SIZE && bandPlanInset <= 0.0; i++)
	{
		Min = (BandFreq[0][i] - SampleRate/2)*2.0f/SampleRate + (sDDSFreq + dDDSFreq);
		Max = (BandFreq[1][i] - SampleRate/2)*2.0f/SampleRate + (sDDSFreq + dDDSFreq);
		if(Max >= BeginX && Min < EndX)
		{
			pixelsWide = band_font->width(BandStr[i]);
			FpixelsWide = pixelsWide*ScaleWindowX/(sScaleRuleX + dScaleRuleX);
			if(Max >= EndX && Min <= (BeginX + Fox20))
			{
				picture(LeftRange, BeginX + Fox20 - tmpX3, yImg, WidthImgL, tmpX1);
				picture(RightRange, EndX - WidthImgR - tmpX3, yImg, WidthImgR, tmpX2);
				bandName(BeginX + 10*Fox5 + WidthImgL - tmpX3, BandStr[i]);
			}
			else if(Max >= EndX && Min > (BeginX + Fox20) && Min < tmpX7)
			{
				picture(LeftRange, Min - tmpX3, yImg, WidthImgL, tmpX1);
				picture(RightRange, EndX - tmpX3 - WidthImgR, yImg, WidthImgR, tmpX2);
				if(Min < (EndX - WidthImgR - WidthImgL - Fox20 - FpixelsWide))
					bandName(Min - tmpX3 + 2*Fox5 + WidthImgL, BandStr[i]);
			}
			else if(Max < EndX && Min <= (BeginX + Fox20) && Max > tmpX5)
			{
				picture(LeftRange, BeginX - tmpX3 + Fox20, yImg, WidthImgL, tmpX1);
				picture(RightRange, Max - tmpX3 - WidthImgR, yImg, WidthImgR, tmpX2);
				if(Max > tmpX6)
					bandName(BeginX + 10*Fox5 + WidthImgL - tmpX3, BandStr[i]);
			}
			else if(Min >= tmpX4)
				picture(LeftRange, Min - tmpX3, yImg, WidthImgL, tmpX1);
			else if(Max <= tmpX5)
				picture(RightRange, Max - tmpX3 - WidthImgR, yImg, WidthImgR, tmpX2);
			else
			{
				picture(LeftRange, Min - tmpX3, yImg, WidthImgL, tmpX1);
				picture(RightRange, Max - tmpX3 - WidthImgR, yImg, WidthImgR, tmpX2);
				bandName(Min - tmpX3 + Fox5 + WidthImgL, BandStr[i]);
			}
			break;
		}
	}
	// (v337: "Hz" on the part of the frequency scale over the dB / time strip, DbScale)
}

void Panarama::DrawGrid()
{
	const QColor gridCol = QColor::fromRgbF(1.0, 1.0, 1.0, pPanOpt->ui.horizontalSlider->value()/255.0);
	BeginGrid = (sDDSFreq + dDDSFreq)/GridStep;
	int CntStepGrid = (int)BeginGrid;
	BeginGrid -= CntStepGrid;
	BeginGrid *= GridStep;
	int CntD = (Len-(BeginGrid + 1))/GridStep;
	BeginGrid += CntD*GridStep;
	// the zoomed frequency coordinates: screen x = zoomX(i - zt)
	const double zs = sScaleRuleX + dScaleRuleX, zt = sPosZoomPan + dPosZoomPan;
	auto zoomX = [zs, zt](double x) { return zt + zs*x; };

	// the vertical lines over the spectrum area (dotted: Options -> grid style)
	const quint16 stip = (pPanOpt->ui.comboBox_5->currentIndex() == 1) ? 0xAAAA : 0xFFFF;
	if(pPanOpt->ui.chbGridOn->isChecked())
	{
		for(double i = BeginGrid - 1.0; i < EndX; i += GridStep)
		{
			const double x = zoomX(i - zt);
			ctx.line(QPointF(x, 1.0), QPointF(x, posRule), -0.2, gridCol, 1.0, false, stip);
		}
	}

	// the frequency labels and their dots under the scale line
	BeginGrid -= CntD*GridStep;
	QString StrNum;
	double Num = -(CntStepGrid)*StepNum;		// signed: below 0 Hz the labels are negative
	while((BeginGrid - 1.0) <= BeginX)
	{
		BeginGrid += GridStep;
		Num += StepNum;
	}
	const QColor ruleText = Theme::qcolor("color.text.primary");
	// v355: up to the right edge as from the left one (60 px were kept free for "Hz", which is on
	// the strip at the right since v337)
	for(double i = BeginGrid - 1.0; i < EndX; i += GridStep)
	{
		StrNum = freqToStr(qRound(Num*1000000));
		OffsetNum = rule_font->width(StrNum)/(double)width()/(sScaleRuleX + dScaleRuleX);
		rule_font->draw(zoomX(i - OffsetNum - zt), posRule - oy10 - oy5, StrNum, ruleText);
		Num += StepNum;
		ctx.point(QPointF(zoomX(i - zt), posRule - oy2_5), -0.98, QColor(Qt::white), 4.0);
	}
}

void Panarama::draw_filter_rect(int freq, int low, int high, QColor color, bool draw_edge, QColor edge_color, GLdouble z_pos)
{
	const double zs = sScaleRuleX + dScaleRuleX, zt = sPosZoomPan + dPosZoomPan;
	GLdouble filter_x_offset = freq * 2.0 / SampleRate - zt;
	GLfloat tmpPosX1 = filter_x_offset + low * 2.0 / SampleRate;
	GLfloat tmpPosX2 = filter_x_offset + high * 2.0 / SampleRate;
	// the spectrum area, the zoomed frequency coordinates
	const double x1 = zt + zs*tmpPosX1, x2 = zt + zs*tmpPosX2;
	ctx.fillRect(x1, posRule, x2, 1.0, z_pos, color);
	if(draw_edge && edge_color.alpha() != 0)
	{
		ctx.line(QPointF(x1, 1.0), QPointF(x1, posRule), z_pos, edge_color, 1.5);
		ctx.line(QPointF(x2, posRule), QPointF(x2, 1.0), z_pos, edge_color, 1.5);
	}
}

void Panarama::draw_filter_center(int freq, QColor color, QColor higlight_color, GLdouble z_pos)
{
	const double zs = sScaleRuleX + dScaleRuleX, zt = sPosZoomPan + dPosZoomPan;
	const double x = zt + zs*(freq * 2.0 / SampleRate - zt);
	ctx.line(QPointF(x, 1.0), QPointF(x, posRule), z_pos, color, 2.0);
	if(higlight_color.alpha() != 0)
	{
		const double shift = 2 * ScaleWindowX;		// 2 px
		ctx.fillRect(x - shift, posRule, x + shift, 1.0, z_pos, higlight_color);
	}
}

// Band plan strip at the top of the panorama: 50 % transparent bands, colour to colour without
// separating lines, with the band and its use; Extra only parts in light shades of the colour.
// The longest label that fits is shown.

// The band plan colours, style Soft (the panorama's strip; v340: also the quick memory buttons)
static const GLubyte kBpSoftColors[][3] = {
	{ 220,  30,  30 },	// BP_CW			red
	{ 255, 170, 200 },	// BP_CW_EXTRA		light pink
	{  30, 170,  70 },	// BP_PHONE			green
	{ 160, 235, 170 },	// BP_PHONE_EXTRA	light green
	{  50, 120, 240 },	// BP_DATA			blue
	{   0, 160, 160 },	// BP_ALL			teal
	{ 240, 150,  20 },	// BP_SPECIAL		orange
	{ 150, 110, 220 },	// BP_FM			violet
	{ 220, 200,  40 },	// BP_CHAN			yellow
	{ 170,  60, 170 },	// BP_BC			purple
	{ 128, 128, 128 },	// BP_OTHER			grey
	{ 235, 235, 235 },	// BP_TIME			white
	{  95,  95,  95 },	// BP_FIXED			dark grey
	{  30,  90, 200 },	// BP_MARITIME		sea blue
	{  80, 180, 235 },	// BP_AERO			sky blue
	{ 160, 105,  50 },	// BP_NAV			brown
	{ 140, 165,  40 }	// BP_SCIENCE		olive
};

// v340: the band plan colour at a frequency (an amateur segment before the others), the colour
// of the file when it has one; none in the plan: the dark grey of AetherSDR (#304050)
QColor Panarama::bandPlanColorAt(double hz)
{
	const QVector<BandPlanItem> &bp = bandPlan();
	const BandPlanItem *hit = nullptr;
	for(int b = 0; b < bp.size(); b++)
	{
		const BandPlanItem &e = bp[b];
		if(fabs(hz) < e.startHz || fabs(hz) > e.endHz)
			continue;
		if(!hit || (e.zone == BZ_HAM && hit->zone != BZ_HAM))
			hit = &e;
	}
	if(!hit)
		return QColor(0x30, 0x40, 0x50);
	const GLubyte *c = hit->hasRgb ? hit->rgb : kBpSoftColors[hit->type];
	return QColor(c[0], c[1], c[2]);
}

void Panarama::DrawBandPlan()
{
	if(bandPlanInset <= 0.0 || !info_font)
		return;
	// Shade: pure colours, transparent fill as the TX filter shade. Soft: pastel colours, 50 %
	// fill. No edge lines.
	static const GLubyte pure[][3] = {
		{ 255,   0,   0 },	// BP_CW			red
		{ 255, 110, 180 },	// BP_CW_EXTRA		pink
		{   0, 255,   0 },	// BP_PHONE			green
		{ 150, 255, 150 },	// BP_PHONE_EXTRA	light green
		{   0, 140, 255 },	// BP_DATA			blue
		{ 255,   0, 255 },	// BP_ALL			magenta
		{ 255, 128,   0 },	// BP_SPECIAL		orange
		{ 170,  80, 255 },	// BP_FM			violet
		{ 255, 255,   0 },	// BP_CHAN			yellow
		{  40,  80, 255 },	// BP_BC			blue
		{ 200, 200, 200 },	// BP_OTHER			light grey
		{ 255, 255, 255 },	// BP_TIME			white
		{ 140, 140, 140 },	// BP_FIXED			grey
		{   0, 255, 255 },	// BP_MARITIME		cyan
		{   0, 255, 160 },	// BP_AERO			spring green
		{ 210, 130,  40 },	// BP_NAV			brown
		{ 150, 150, 255 }	// BP_SCIENCE		lavender
	};
	const GLubyte (*colors)[3] = kBpSoftColors;		// v340: shared with bandPlanColorAt
	const GLdouble y1 = 1.0;
	const GLdouble y0 = 1.0 - bandPlanInset;
	// left limit: the edge of the panorama (v335: the dB scale is a widget of its own)
	const GLdouble xl = -1.0;

	const bool hamOnly = pPanOpt->chbHamOnly->isChecked();
	// style (list order): 0 Shade (as the TX filter shade: pure colours, fill alpha 85, labels
	// 50 % transparent), 1 Soft (pastel colours, 50 % fill), 2 Hard (the Soft colours, but over
	// the grid: the strip hides the grid lines - contrasty, as the band plan was drawn before)
	const int style = pPanOpt->cbBandPlanStyle->currentIndex();
	const bool hard = (style == 2);
	const bool shade = (style == 0);
	const bool contour = shade;		// pure colours, the band plan font
	PanFont *font = (contour && bandplan_font) ? bandplan_font : info_font;
	// Soft, Shade: no depth writes - the grid and the filter (drawn later, further away in
	// depth) show through the strip as through the TX filter shade. Hard: depth writes on,
	// the strip covers them.
	const rgl::Context::DrawState saved = ctx.drawState();
	ctx.setDepthWrite(hard);
	const QVector<BandPlanItem> &bp = bandPlan();	// MicronSDR/bandplan.txt (the user's)
	for(int b = 0; b < bp.size(); b++)
	{
		const BandPlanItem &e = bp[b];
		if(hamOnly && e.zone != BZ_HAM)		// not amateur
			continue;
		GLdouble x0 = screenXForHz(e.startHz);
		GLdouble x1 = screenXForHz(e.endHz);
		if(x1 <= xl || x0 >= 1.0)
			continue;
		GLdouble c0 = qMax(x0, xl), c1 = qMin(x1, 1.0);
		const GLubyte *c = e.hasRgb ? e.rgb : (contour ? pure[e.type] : colors[e.type]);

		// Shade: transparency 82 % - 15 % = 67 % (alpha 85)
		ctx.fillRect(c0, y0, c1, y1, -0.6, QColor(c[0], c[1], c[2], shade ? 85 : 128));
		int widthPx = (int)((c1 - c0)/ScaleWindowX);
		for(int l = 0; l < e.label.size(); l++)
		{
			const QString &str = e.label[l];
			int tw = font->width(str);
			if(tw + 6 > widthPx)
				continue;
			GLdouble tx = (c0 + c1)/2.0 - tw*ScaleWindowX/2.0;
			// the font puts the text box (font height) descent + 1 px below the given y:
			// the box bottom 2 px above the strip bottom
			GLdouble ty = y0 + (2 + infoFontDescent + 1) * ScaleWindowY;
			// Shade: the labels 50 % transparent
			font->draw(tx, ty, str, shade ? QColor(255, 255, 255, 128) : QColor(Qt::white));
			break;
		}
	}
	ctx.setDrawState(saved);
}

void Panarama::draw_filter_info(int vfo, int freq, int low, int high, bool show_rxtx_mark, bool is_tx, bool visible_filter_info, bool draw_on_left_side, QString vfo_name)
{
	GLdouble z_pos = -0.75;
	QString head_str;
	QColor h_color;
	QString vfo_str = vfo_name + ": " + freqToStr(vfo) + " Hz";

	if(is_tx)
	{
		head_str = "TX";
		h_color = QColor(255, 0, 0, 255);
	}
	else
	{
		head_str = "RX";
		h_color = QColor(150, 150, 150, 255);
	}

	GLdouble x_pos;
	GLdouble y_pos = 1 - bandPlanInset; // top, below the band plan strip

	GLdouble filters = freq * 2.0 / SampleRate;
	GLdouble pans = (sPosZoomPan + dPosZoomPan);
	GLdouble scale_x = sScaleRuleX + dScaleRuleX;
	GLdouble filter_x_offset = (filters - pans) * scale_x + pans;

	GLdouble vfo_text_width = info_font->width(vfo_str) * ScaleWindowX;

	GLdouble from_center_padding = 7 * ScaleWindowX; // 7px
	GLdouble left_padding = from_center_padding + vfo_text_width;
	GLdouble right_padding = from_center_padding;

	bool can_draw_left = (filter_x_offset - left_padding) > -1;
	bool can_draw_right = (filter_x_offset + right_padding + vfo_text_width) < 1;
	bool is_left_side;

	if(draw_on_left_side)
		is_left_side = can_draw_left;
	else
		is_left_side = !can_draw_right;

	GLdouble rxtx_mark_x_pos;
	if(is_left_side)
	{
		x_pos = filter_x_offset - left_padding;
		rxtx_mark_x_pos = filter_x_offset - from_center_padding - band_font->width(head_str) * ScaleWindowX;
	}
	else
	{
		x_pos = filter_x_offset + right_padding;
		rxtx_mark_x_pos = x_pos;
	}

	if(show_rxtx_mark)
	{
		y_pos -= band_font->height() * ScaleWindowY;
		band_font->draw(rxtx_mark_x_pos, y_pos, head_str, h_color);
	}

	GLdouble info_h = info_font->height() * ScaleWindowY;
	y_pos -= info_h;
	// the active receiver: its label fully bright and opaque, the other one dimmed as before
	bool active = (vfo_name == "A") ? (rxFocus == 0 || !IsFilter2) : (rxFocus == 1 && IsFilter2);
	if(active)
		info_font->draw(x_pos, y_pos, vfo_str, QColor(255, 255, 255, 255));
	else
		info_font->draw(x_pos, y_pos, vfo_str);

	y_pos -= info_h;

	if(visible_filter_info)
	{
		QString low_str = "L: " + freqToStr(low) + " Hz";
		QString high_str = "H: " + freqToStr(high) + " Hz";
		QString freq_str = "F: " + freqToStr(freq) + " Hz";

		y_pos -= info_h;
		info_font->draw(x_pos, y_pos, low_str);
		y_pos -= info_h;
		info_font->draw(x_pos, y_pos, high_str);
		y_pos -= info_h;
		info_font->draw(x_pos, y_pos, freq_str);
	}
}

// Is the frequency of a filter (offset from the panorama centre, Hz) in an amateur band of the
// band plan (CW / phone / data / all modes / 60 m channels; negative frequencies by |f|)?
static bool isHamHz(double hz)
{
	hz = fabs(hz);
	const QVector<BandPlanItem> &bp = bandPlan();	// MicronSDR/bandplan.txt (the user's)
	for(int b = 0; b < bp.size(); b++)
	{
		const BandPlanItem &e = bp[b];
		if(e.zone == BZ_HAM && hz >= e.startHz && hz <= e.endHz)
			return true;
	}
	return false;
}

bool Panarama::isHamFilterHz(int filterHz) const
{
	return txAnywhere || isHamHz((double)(SampleRate/2 - (sFreqDDS + dFreqDDS) + filterHz));
}

void Panarama::DrawFilter()
{
	double fvfob = ((sFilter2 + dFilter2) - (sDDSFreq + dDDSFreq) + 1.0) * SampleRate/2.0;
	double fvfoa = ((sFilter + dFilter) - (sDDSFreq + dDDSFreq) + 1.0) * SampleRate/2.0;

	int vfob = qRound(fvfob);
	int vfoa = qRound(fvfoa);
	bool vfo_ab = vfoa < vfob;

	QColor tx_color(254, 0, 0, 47);
	QColor tx_edge_color(255, 0, 0, 127);

	GLdouble z_tx_f = -0.38;
	GLdouble z_tx_c = -0.39;
	GLdouble z_rx2_f = -0.40;
	GLdouble z_rx2_c = -0.41;
	GLdouble z_rx1_f = -0.42;
	GLdouble z_rx1_c = -0.43;

	bool rx1_filter_is_tx = false;

	int freq = GetFilter();
	double band_tx_low = BandTxLow;
	double band_tx_high = BandTxHigh;

	if(Mode == CWL || Mode == CWU)
	{
		int pitch = pitchVal;
		band_tx_low = -10 + pitch;
		band_tx_high = 10 + pitch;
	}

	// the red TX shade only where the transmitter would be in an amateur band; none when the
	// band is empty (FreeDV in receive: its edge would be a red line at the dial frequency)
	// no shade in CW (its 20 Hz stripe lay on the pitch line) and with the RTTY decoder (receive only)
	// v306: and only while transmitting (in receive the filter keeps its own colour)
	const bool tx_shade = band_tx_high > band_tx_low && !rttyOn && Mode != CWL && Mode != CWU && TRxMode == TX;
	const int xit = xitShift();				// XIT: the transmitter is shifted, its shade with it
	if(TxVfo == 0)
	{
		if(tx_shade && isHamFilterHz(freq + xit))
			draw_filter_rect(freq + xit, band_tx_low, band_tx_high, tx_color, true, tx_edge_color, z_tx_f);
	}
	else
	{
		GLdouble filter2 = sFilter2 + dFilter2;

		if((filter2 > 1.0 || filter2 < -1.0) && (TRxMode == TX))
		{
			if(tx_shade && isHamFilterHz(freq + xit))
				draw_filter_rect(freq + xit, band_tx_low, band_tx_high, tx_color, true, tx_edge_color, z_tx_f);
			rx1_filter_is_tx = true;
		}
		else
		{
			int freq2 = GetFilter2();
			double b2_low = BandTxLow, b2_high = BandTxHigh;
			if(IsFilter2 && (Mode2 == CWL || Mode2 == CWU))
			{
				b2_low = -10 + pitchVal2;
				b2_high = 10 + pitchVal2;
			}
			else if(!IsFilter2)
			{
				b2_low = band_tx_low;
				b2_high = band_tx_high;
			}
			const bool cw2 = IsFilter2 ? (Mode2 == CWL || Mode2 == CWU) : (Mode == CWL || Mode == CWU);
			if(b2_high > b2_low && !cw2 && !rttyOn && TRxMode == TX && isHamFilterHz(freq2 + xit + (IsFilter2 ? pitchVal2 : 0)))
				draw_filter_rect(freq2 + xit, b2_low, b2_high, tx_color, true, tx_edge_color, z_tx_f);

			if(!IsFilter2)
			{
				// the VFO B TX line; CW: at the TX frequency itself (the pitch from the carrier)
				draw_filter_center(freq2 + xit + ((Mode == CWL || Mode == CWU) ? pitchVal : 0), Qt::red, Qt::transparent, z_tx_c);
				draw_filter_info(vfob, freq2, band_tx_low, band_tx_high, true, true, false, !vfo_ab, "B");
			}
		}
	}

	int rit = isRitOn ? getRitValue() : 0;

	QColor filter_col = pPanOpt->pColorFilter1->getColor();
	QColor filter_hi(Qt::white);
	filter_hi.setAlpha(0);			// no highlight of the filter line under the pointer

	// FreeDV: the zero line in the centre of the filter (the centre of the signal: tuning by eye).
	// CW: no carrier line - the receiver's carrier (the BFO) is not a frequency of the operator:
	// the pitch line is the station heard at the pitch tone and the TX frequency
	if(Mode != CWL && Mode != CWU && !rttyOn)		// RTTY: the mark / space lines instead
		draw_filter_center(freq + rit + (Mode == FDV ? pitchVal : 0), filter_col, filter_hi, z_rx1_c);

	if(rttyOn && Mode != CWL && Mode != CWU && Mode != AM && Mode != SAM && Mode != FMN && Mode != DRM)
	{
		// RTTY: the mark and the space - the two humps of the signal tuned onto them
		QColor cw_col = pPanOpt->pColorPitch1->getColor();
		QColor cw_hi(Qt::white);
		cw_hi.setAlpha(AlphaColorPich);
		const int side = (Mode == LSB || Mode == DIGL) ? -1 : 1;
		draw_filter_center(freq + rit + side * (rttyCentre - rttyShift / 2), cw_col, cw_hi, z_rx1_c);
		draw_filter_center(freq + rit + side * (rttyCentre + rttyShift / 2), cw_col, cw_hi, z_rx1_c);
	}
	else if(Mode == CWL || Mode == CWU || Mode == DIGU || Mode == DIGL)
	{
		QColor cw_col = pPanOpt->pColorPitch1->getColor();
		QColor cw_hi(Qt::white);
		cw_hi.setAlpha(AlphaColorPich);
		int pitch = pitchVal;
		draw_filter_center(freq + rit + pitch, cw_col, cw_hi, z_rx1_c);
	}

	double bflow, bfhigh;
	bflow = (sBandPassLow + dBandPassLow)*SampleRate/2.0;
	bfhigh = (sBandPassHigh + dBandPassHigh)*SampleRate/2.0;

	QColor edge_color(194, 252, 200, AlphaColor);
//	qDebug()<<"AlphaColor:"<<AlphaColor;
//	qDebug()<<"AlphaColor2:"<<AlphaColor2;
//	qDebug()<<"AlphaColorCF:"<<AlphaColorCF;
//	qDebug()<<"AlphaColorCF2:"<<AlphaColorCF2;
//	qDebug()<<"AlphaColorDbm:"<<AlphaColorDbm;
//	qDebug()<<"AlphaColorPich:"<<AlphaColorPich;
//	qDebug()<<"AlphaColorPich2:"<<AlphaColorPich2;
	
	QColor f_color = pPanOpt->pColorBandFilter1->getColor();
	f_color.setAlpha(pPanOpt->ui.hslTransparentFilter1->value());

	draw_filter_rect(freq + rit, bflow, bfhigh, f_color, IsDrawFilterEdges, edge_color, z_rx1_f);

	bool show_filter_info = IsVisibleInfo && IsWindow &&
			(
				(ActionObject == PRESS_LEFT_CF) ||
				(ActionObject == PRESS_LEFT_BF_LEFT) ||
				(ActionObject == PRESS_LEFT_BF_RIGHT) ||
				(LastPosObject == BAND_FILTER) ||
				(LastPosObject == LEFT_BAND) ||
				(LastPosObject == RIGHT_BAND)
				);

	bool rxtx_mark = IsFilter2 || (TxVfo == 1);
	bool is_tx = (TxVfo == 0) || rx1_filter_is_tx;
	draw_filter_info(vfoa, freq, bflow, bfhigh, rxtx_mark, is_tx, show_filter_info, vfo_ab, "A");


	if(IsFilter2)
	{
		int freq2 = GetFilter2();

		QColor filter2_col = pPanOpt->pColorFilter2->getColor();
		QColor filter2_hi(Qt::white);
		filter2_hi.setAlpha(AlphaColorCF2 * 255);

		// the second receiver: no carrier line in CW either (its pitch line below)
		if(Mode2 != CWL && Mode2 != CWU)
			draw_filter_center(freq2, filter2_col, filter2_hi, z_rx2_c);

		QColor rx2_edge_color(194, 252, 200, AlphaColor2);
		QColor rx2_color = pPanOpt->pColorBandFilter2->getColor();
		rx2_color.setAlpha(pPanOpt->ui.hslTransparentFilter2->value());

		double bflow, bfhigh;
		GetBandFilter2(bflow, bfhigh);

		draw_filter_rect(freq2, bflow, bfhigh, rx2_color, IsDrawFilterEdges2, rx2_edge_color, z_rx2_f);

		if(Mode2 == CWL || Mode2 == CWU || Mode2 == DIGU || Mode2 == DIGL)
		{
			QColor cw2_col = pPanOpt->pColorPitch2->getColor();
			QColor cw2_hi(Qt::white);
			cw2_hi.setAlpha(AlphaColorPich2);
			int pitch = pitchVal2;
			draw_filter_center(freq2 + pitch, cw2_col, cw2_hi, z_rx2_c);
		}

		bool show_filter_info = IsVisibleInfo && IsWindow &&
				(
					(ActionObject == PRESS_LEFT_CF2) ||
					(ActionObject == PRESS_LEFT_BF_LEFT) ||
					(ActionObject == PRESS_LEFT_BF_RIGHT) ||
					(LastPosObject == BAND_FILTER2) ||
					(LastPosObject == LEFT_BAND2) ||
					(LastPosObject == RIGHT_BAND2)
					);


		bool is_tx = (TxVfo == 1);
		draw_filter_info(vfob, freq2, bflow, bfhigh, true, is_tx, show_filter_info, !vfo_ab, "B");
	}
}

void Panarama::DrawSpectr()
{
	float tmpS = sScaleRuleX + dScaleRuleX;
	float tmp2 = sFilter+ dFilter-sPosZoomPan - dPosZoomPan;
	float tmpF = tmp2;
	float tmpL = -RIT_LIMIT*2.0f/SampleRate;
	if(isRitOn)
	{
		tmp2 += sRit + dRit;
		// the RIT range around the filter, in the zoomed frequency coordinates of the spectrum
		// area: screen x = zoomX(u), y = areaY(v) (v 0 .. 1)
		const double zt = sPosZoomPan + dPosZoomPan;
		auto zoomX = [zt, tmpS](double u) { return zt + tmpS*u; };
		const double pr = posRule;
		const double xa = zoomX(tmpF - tmpL), xb = zoomX(tmpF + tmpL), xc = zoomX(tmpF);
		const double tx = zoomX(tmpL + 1.2*ox5 + tmpF), ty = 1.0 - oy20;
		if(alphaRitLim <= 0.0f)
			band_font->draw(tx, ty, tr("RIT"));
		else
			info_font->draw(tx, ty, tr("Out of range!"));
		ctx.fillRect(xa, pr, xb, 1.0, -0.05, QColor::fromRgbF(1.0, 1.0, 1.0, 0.2));
		QColor fc = pPanOpt->pColorFilter1->getColor();
		fc.setAlphaF(qBound(0.0f, alphaRitLim, 1.0f));
		ctx.line(QPointF(xa, 1.0), QPointF(xa, pr), -0.06, fc);
		ctx.line(QPointF(xb, pr), QPointF(xb, 1.0), -0.06, fc);
		fc.setAlphaF(0.6);
		ctx.line(QPointF(xc, 1.0), QPointF(xc, pr), -0.06, fc, 1.0, false, 0xAAAA);	// dotted
	}
	Len = BeginX + 1;
	StepCount = ((int)(Len/Step));
	float Zero = sOffsetDbm + dOffsetDbm;
	// Device frames: the spectrum on the same x mapping as the filter, the grid, the frequency
	// scale and the mouse (p + z*(x - p), see screenXForHz). The old DttSP buffer was drawn
	// 2.5 px * (1 - 1/zoom) to the right; that shift put the signals beside the filter.
	float tmp1 = sPosZoomPan + dPosZoomPan - (spectrumFramePeriod > 0 ? 0.0f : ox2_5/(sScaleRuleX + dScaleRuleX));
	// the spectrum coordinates: screen x = specX(x - tmp1), y = specY(level in dB)
	const double lenDb = sLenDbmY + dLenDbmY, pr = posRule;
	auto specX = [tmp1, tmpS](double x) { return tmp1 + tmpS*x; };
	auto specY = [pr, lenDb, Zero](double level) { return pr + (1.0 - pr)*(level - Zero)/lenDb; };
	GLdouble Begin = -1 + Step*StepCount;
	GLdouble stepX = Step;
	int jStart = StepCount, jEnd = SizeSpBuff-1;
	const bool devMode = spectrumFramePeriod > 0;
	if(devMode)
	{
		// Device frames: pSpBuff has one point per screen pixel of the visible window
		Begin = tmp1 + (-1.0 + 1.0/SizeSpBuff - tmp1)/tmpS;
		stepX = (2.0/SizeSpBuff)/tmpS;
		jStart = 0;
		jEnd = SizeSpBuff;
	}
	if(pPanOpt->ui.cbPanType->currentIndex() == LINES)
	{
		// the line: two equal points per pixel (as before); the fill: the strip down to Zero
		int arr_sz = 0;
		const float yZero = (float)specY(Zero);
		for(int j = jStart, i = 0; (devMode || Begin < EndX) && j < jEnd; j++, i += 6, arr_sz += 2)
		{
			const float x = (float)specX(Begin - tmp1);
			const float y = (float)specY((pSpBuff[j] < Zero) ? Zero : pSpBuff[j]);
			ArrayV[i] = x;  ArrayV[i+1] = y;  ArrayV[i+2] = -0.5f;
			ArrayV[i+3] = x; ArrayV[i+4] = y; ArrayV[i+5] = -0.5f;
			ArrayV2[i] = x;  ArrayV2[i+1] = y;  ArrayV2[i+2] = -0.1f;
			ArrayV2[i+3] = x; ArrayV2[i+4] = yZero; ArrayV2[i+5] = -0.1f;
			Begin += stepX;
		}
		ctx.arrays(rgl::Context::LineStrip, ArrayV, 3, nullptr, 0, arr_sz, ColorLine, 1.0, false);
		ctx.arrays(rgl::Context::TriStrip, ArrayV2, 3, nullptr, 0, arr_sz, ColorSp);
	}
	else
	{
		// the gradient fill: ColorTop at the level, ColorBot at Zero
		std::vector<float> xyz;
		std::vector<quint8> rgba;
		const float yZero = (float)specY(Zero);
		const quint8 top[4] = { (quint8)ColorTop.red(), (quint8)ColorTop.green(), (quint8)ColorTop.blue(), (quint8)ColorTop.alpha() };
		const quint8 bot[4] = { (quint8)ColorBot.red(), (quint8)ColorBot.green(), (quint8)ColorBot.blue(), (quint8)ColorBot.alpha() };
		for(int j = jStart; (devMode || Begin < EndX) && j < jEnd; j++)
		{
			const float x = (float)specX(Begin - tmp1);
			const float y = (float)specY((pSpBuff[j] < Zero) ? Zero : pSpBuff[j]);
			xyz.insert(xyz.end(), { x, y, -0.1f, x, yZero, -0.1f });
			rgba.insert(rgba.end(), top, top + 4);
			rgba.insert(rgba.end(), bot, bot + 4);
			Begin += stepX;
		}
		ctx.arrays(rgl::Context::TriStrip, xyz.data(), 3, rgba.data(), 4, (int)xyz.size()/3, Qt::white);
	}
	// TX spectrum: the peak hold line over the averaged spectrum
	if(txFix && !txFast && spectrumFramePeriod > 0 && txPeakN == SizeSpBuff && SizeSpBuff > 0)
	{
		GLdouble Begin = tmp1 + (-1.0 + 1.0/SizeSpBuff - tmp1)/tmpS;
		GLdouble stepX = (2.0/SizeSpBuff)/tmpS;
		std::vector<float> xyz;
		xyz.reserve((size_t)SizeSpBuff*3);
		for(int j = 0; j < SizeSpBuff; j++)
		{
			float y = (txPeakView[j] < Zero) ? Zero : txPeakView[j];
			xyz.insert(xyz.end(), { (float)specX(Begin - tmp1), (float)specY(y), -0.45f });
			Begin += stepX;
		}
		ctx.arrays(rgl::Context::LineStrip, xyz.data(), 3, nullptr, 0, SizeSpBuff, QColor::fromRgbF(1.0, 0.82, 0.25, 0.9));
	}
}

void Panarama::MeanTimer()
{
	for(int i = 0; i < BUFF_SIZE; i++)
	{
		float Tmp = 0;
		for(int j = 0; j < MeanBuff; j++)
			Tmp += pCircleBuff[j][i];
		pBuff[i] = Tmp/10;
	}
}

void Panarama::DrawDbm()
{
	// v335: the dB panel (its field, labels and ticks) is the DbScale widget at the left of the
	// panorama; here only the grid lines, from the edge of the panorama
	const double offs = SaveOffsetDbm, len = SaveLenDbmY, pr = posRule;
	auto dbY = [offs, len, pr](double level) { return pr + (1.0 - pr)*(level - offs)/len; };
	int x = (-200-SaveOffsetDbm)/StepDbm;
	--x *= StepDbm;
	const quint16 stip = (pPanOpt->ui.comboBox_5->currentIndex() == 1) ? 0xAAAA : 0xFFFF;
	if(pPanOpt->ui.chbGridOn->isChecked())
	{
		// lines where the TRUE level (display + dbLabelShift) is a multiple of the step
		const double a = pPanOpt->ui.horizontalSlider->value()/255.0;
		float sh = (float)qRound(dbLabelShift);
		for(float i = -200 - x - sh; i < (SaveOffsetDbm + SaveLenDbmY); i += StepDbm)
		{
			int t = qRound(i + sh);
			const double al = (t%10 == 0) ? a : ((t%5 == 0) ? a - 0.03 : a - 0.06);
			ctx.line(QPointF(-1.0, dbY(i)), QPointF(1.0, dbY(i)), -0.2,
			         QColor::fromRgbF(1.0, 1.0, 1.0, qBound(0.0, al, 1.0)), 1.0, false, stip);
		}
	}
}

// v336: the time of one waterfall line, ms (0: the waterfall does not run): one line per device
// frame, or a line of the period of Options (whole frames, the mean rate exact) when it is longer
double Panarama::wfMsPerRow() const
{
	if(spectrumFramePeriod <= 0)
		return 0.0;
	return (double)qMax(spectrumFramePeriod, wfLinePeriodMs);
}

// v335: the dB scale widget (v336: at the right of the panorama, the time scale beside the waterfall)
DbScale::DbScale(Panarama *p, QWidget *parent) : QWidget(parent), pan(p)
{
	setAttribute(Qt::WA_OpaquePaintEvent, true);
	setMouseTracking(true);
	setCursor(Qt::SizeVerCursor);		// v337: the up-down arrows, as over the dBm strip of AetherSDR
	p->setDbScale(this);
}

void DbScale::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	const QColor bg = Theme::qcolor("color.statusbar.background"), edge = Theme::qcolor("color.statusbar.line");
	p.fillRect(rect(), bg);
	const int H = pan->height();
	const double pr = pan->posRule;
	const int specH = qRound((1.0 - pr)*H/2.0);		// the spectrum area (above the frequency scale)
	// v337: the frequency scale goes on over the strip (its top line, "Hz" in it): the strip in
	// two halves, the dB scale above, the time scale below; the edge at the panorama around it
	const int ruleH = (int)RULE_HEIGH;
	p.setPen(edge);
	p.drawLine(0, 0, 0, specH - 1);
	p.drawLine(0, specH + ruleH, 0, height());
	p.drawLine(0, specH, width(), specH);
	{
		QFont rf = QApplication::font();
		p.setFont(rf);
		p.setPen(Theme::qcolor("color.text.primary"));
		p.drawText(QRect(0, specH + 1, width(), ruleH - 1), Qt::AlignCenter, "Hz");
	}
	if(H <= 0)
		return;
	// v363: the dB labels muted and in the font of the time scale (Verdana 7, the secondary text
	// colour); the arrow row of v356 removed
	QFont f("Verdana", 7);
	p.setFont(f);
	const QFontMetrics fm(f);
	// the dB scale beside the spectrum: the ticks at the edge, the labels after them
	if(specH > 50 && pan->StepDbm > 0.0 && pan->SaveLenDbmY > 0.0)	// as before: no labels on a low spectrum
	{
		const double offs = pan->SaveOffsetDbm, len = pan->SaveLenDbmY;
		auto py = [offs, len, pr, H](double level) { return (1.0 - (pr + (1.0 - pr)*(level - offs)/len))*H/2.0; };
		p.save();
		const int labelTop = HEADER_H + 2;				// v363: under the button row
		p.setClipRect(1, labelTop, width() - 1, qMax(0, specH - labelTop));
		const QColor text = Theme::qcolor("color.text.secondary");	// v363: as the time scale
		int x = (-200-offs)/pan->StepDbm;
		--x *= pan->StepDbm;
		const float shLbl = (float)qRound(pan->dbLabelShift);
		for(float i = (-200 - x) - shLbl; i < offs + len; i += pan->StepDbm)
		{
			const double y = py(i);
			const int shown = qRound(i + shLbl);			// true dBFS: data are in the FPGA scale
			p.setPen(QPen(Qt::white, 1.2));
			p.drawLine(QPointF(1.0, y), QPointF(5.0, y));
			p.setPen(text);
			p.drawText(QRectF(7, y - fm.height()/2.0, width() - 8, fm.height()), Qt::AlignLeft | Qt::AlignVCenter, QString::number(shown));
		}
		p.restore();
	}
	// v336: the time scale beside the waterfall (AetherSDR drawTimeScale): 0 at the newest line,
	// one waterfall line per screen pixel (the widget's pixels times the display scale)
	const double msRow = pan->wfMsPerRow();
	if(msRow <= 0.0)
		return;
	const int wfTop = qRound((1.0 - pr)*H/2.0) + RULE_HEIGH - 1 + pan->pan3dHeightPx();
	const int wfH = H - wfTop;
	if(wfH < 30)
		return;
	QFont tf("Verdana", 7);
	p.setFont(tf);
	const QFontMetrics tm(tf);
	const double secPerPx = msRow*pan->devicePixelRatioF()/1000.0;
	const double totalSec = wfH*secPerPx;
	const int minSpacing = qMax(18, tm.height() + 4);
	const double rawStep = totalSec/qMax(1, wfH/minSpacing);
	static const double nice[] = { 1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 900, 1800, 3600 };
	double step = nice[sizeof(nice)/sizeof(nice[0]) - 1];
	for(double c : nice)
		if(c >= rawStep) { step = c; break; }
	auto label = [](double sec) {
		const int s = (int)lround(sec);
		if(s < 60)
			return QString("%1s").arg(s);
		if(s < 3600)
			return QString("%1m").arg((int)lround(s/60.0));
		return QString("%1h").arg(QString::number(s/3600.0, 'f', (s % 3600) ? 1 : 0));
	};
	p.setClipRect(1, wfTop, width() - 1, wfH);
	const QColor tick = Theme::qcolor("color.statusbar.line");
	const QColor text2 = Theme::qcolor("color.text.secondary");
	for(double sec = 0; sec <= totalSec; sec += step)
	{
		const int y = wfTop + (int)(sec/secPerPx);
		if(y > H - 5)
			break;
		p.setPen(tick);
		p.drawLine(1, y, 5, y);
		p.setPen(text2);
		p.drawText(QRect(7, y - (sec == 0 ? 0 : tm.height()/2), width() - 8, tm.height()), Qt::AlignLeft | Qt::AlignVCenter, label(sec));
	}
}

// the events as those of the panorama's dB panel (x outside the panorama: no spot or filter there)
void DbScale::forward(QMouseEvent *e)
{
	const QPointF at(-1.0, e->position().y());
	QMouseEvent me(e->type(), at, pan->mapToGlobal(at), e->button(), e->buttons(), e->modifiers());
	pan->dbExternal = true;
	switch(e->type())
	{
	case QEvent::MouseButtonPress:		pan->mousePressEvent(&me); break;
	case QEvent::MouseMove:				pan->mouseMoveEvent(&me); break;
	case QEvent::MouseButtonRelease:	pan->mouseReleaseEvent(&me); break;
	default: break;
	}
	pan->dbExternal = held;				// a drag: its moves and its release are the dB panel's too
	update();
}

// v337: the part of the frequency scale over the strip (no dB panel there)
bool DbScale::onRule(int y) const
{
	const int specH = qRound((1.0 - pan->posRule)*pan->height()/2.0);
	return y >= specH && y < specH + (int)RULE_HEIGH;
}

// v338: the time scale: below the frequency scale (the waterfall's part of the strip)
bool DbScale::onTime(int y) const
{
	const int specH = qRound((1.0 - pan->posRule)*pan->height()/2.0);
	return y >= specH + (int)RULE_HEIGH;
}

void DbScale::mousePressEvent(QMouseEvent *e)
{
	const int y = e->position().y();
	if(onRule(y))
		return;
	if(y < HEADER_H)
	{
		// v356: the button row's place (its widget lies over it); v358: it moves the popped out
		// window (no caption strip there)
		QWidget *w = window();
		if(e->button() == Qt::LeftButton && w->objectName() == QLatin1String("panWindow") && w->windowHandle())
			w->windowHandle()->startSystemMove();
		return;
	}
	if(onTime(y))
	{
		// v338: a drag on the time scale sets the waterfall speed (the WR slider), as the
		// rate drag on the time scale of AetherSDR: up slower, down faster
		if(e->button() == Qt::LeftButton && rateSlider)
		{
			rateDrag = true;
			rateY0 = y;
			rate0 = rateSlider->value();
		}
		return;
	}
	held = true;
	forward(e);
}

void DbScale::mouseMoveEvent(QMouseEvent *e)
{
	const int y = e->position().y();
	if(rateDrag)
	{
		const int span = qMax(1, height() - (int)((1.0 - pan->posRule)*pan->height()/2.0) - (int)RULE_HEIGH);
		const int range = rateSlider->maximum() - rateSlider->minimum();
		const int v = rate0 - (int)lround((double)(rateY0 - y)/span*range);
		rateSlider->setValue(qBound(rateSlider->minimum(), v, rateSlider->maximum()));
		return;
	}
	if(!held)
	{
		// the up-down arrows over the dB and the time scale, the arrow over the frequency scale;
		// v356: the arrow by the buttons over the strip
		const bool rule = onRule(y);
		const bool head = y < HEADER_H;
		setCursor((rule || head) ? Qt::ArrowCursor : Qt::SizeVerCursor);
		if(rule || head || onTime(y))
			return;						// v338: the time scale is not the dB panel
	}
	forward(e);
}

void DbScale::mouseReleaseEvent(QMouseEvent *e)
{
	if(rateDrag)
	{
		if(e->buttons() == Qt::NoButton)
			rateDrag = false;
		return;
	}
	if(!held)
		return;
	if(e->buttons() == Qt::NoButton)
		held = false;
	pan->dbExternal = true;
	forward(e);
}

void DbScale::wheelEvent(QWheelEvent *e)
{
	// the wheel as over the panorama (as over the dB panel before)
	const QPointF at(pan->width() - 1.0, e->position().y());
	QWheelEvent we(at, pan->mapToGlobal(at), e->pixelDelta(), e->angleDelta(), e->buttons(), e->modifiers(),
	               e->phase(), e->inverted());
	pan->wheelEvent(&we);
}

void Panarama::DrawZoomer()
{
	// tied to the screen: in the centre, it moves only while dragged (same as the hit test
	// in faceAtPosition)
	const double triX = (ActionObject == ZOOMER_PRESS) ? zoomerDragX : 0.0;
	const QPointF tri[3] = { QPointF(triX - ox10, posRule - 1.5*oy10), QPointF(triX + ox10, posRule - 1.5*oy10),
	                         QPointF(triX, posRule) };
	ctx.fillTri(tri[0], tri[1], tri[2], -0.7, QColor(Qt::darkCyan));
	ctx.polyline(tri, 3, -0.8, QColor(Qt::white), 2.0, true, true);		// a smooth 2 px outline
}

void Panarama::DrawCursor()
{
	double Num = 0;
	QString StrNum;
	if(ActionObject == UNPRESSED && spotHover >= 0)
	{
		setCursor(Qt::PointingHandCursor);		// over a spot box: no cross, no frequency
		return;
	}
	if(ActionObject == UNPRESSED)
	{
		switch(LastPosObject)
		{
		case RULE:
			setCursor(Qt::PointingHandCursor);
			break;
		case DB_PANEL:
			setCursor(Qt::OpenHandCursor);
			if(!TimerDbmPos.isActive())
				TimerDbmPos.start(PAN_UPDATE);
			break;
		case GRID:
			setCursor(Qt::CrossCursor);
			if(IsVisibleInfo)
			{
				if(IsWindow)
				{
					Num = ((MovePosX - sPosZoomPan - dPosZoomPan)*SampleRate/2.0)/(sScaleRuleX + dScaleRuleX) - (sDDSFreq + dDDSFreq - sPosZoomPan - dPosZoomPan)*SampleRate/2.0 + SampleRate/2.0;
                    StrNum = freqToStr(Num);

					cursor_font->draw(MovePosX + 10*ScaleWindowX, MovePosY + 15*ScaleWindowY, "VFO: "+StrNum+" Hz", Qt::white);
					Num = (MovePosY-(posRule))*(sLenDbmY+dLenDbmY)/(1.0 - (posRule)) + (sOffsetDbm+dOffsetDbm) + dbLabelShift;
                    StrNum = QString("%1").arg(Num, 0, 'f', 1);
					cursor_font->draw(MovePosX + 10*ScaleWindowX, MovePosY - 15*ScaleWindowY, StrNum + " dBm", Qt::white);
				}
			}
			drawCrosshair();
			break;
		case PITCH:
			if(!TimerPichPos.isActive())
				TimerPichPos.start(PAN_UPDATE);
		case MAIN_FILTER:
			if(!TimerFilterPos.isActive())
				TimerFilterPos.start(PAN_UPDATE);

			if(IsVisibleInfo)
			{
				if(!IsWindow)
				{
                    Num = ((sFilter + dFilter)*SampleRate/2.0);
                    StrNum = freqToStr(Num);
                    DrawInfo(MovePosX + 10*ScaleWindowX, MovePosY + 15*ScaleWindowY, "Fiter: "+StrNum+" Hz", Qt::white);
				}
			}

			setCursor(filterCursor());
			break;
		case PITCH2:
			if(!TimerPichPos2.isActive())
				TimerPichPos2.start(PAN_UPDATE);
		case MAIN_FILTER2:
			if(!TimerFilter2Pos.isActive())
				TimerFilter2Pos.start(PAN_UPDATE);
			if(IsVisibleInfo)
			{
				if(!IsWindow)
				{
                    Num = ((sFilter2 + dFilter2)*SampleRate/2.0);
                    StrNum = freqToStr(Num);
                    DrawInfo(MovePosX + 10*ScaleWindowX, MovePosY + 15*ScaleWindowY, "Fiter: "+StrNum+" Hz", ColorFilter2);
				}
			}
			setCursor(filterCursor());
			break;
		case BAND_FILTER:
			if(!TimerDrawFilterEdges.isActive())
			{
				TimerDrawFilterEdges.start(PAN_UPDATE);
				IsDrawFilterEdges = true;
			}
			setCursor(filterCursor());
			break;
		case BAND_FILTER2:
			if(!TimerDrawFilterEdges2.isActive())
			{
				TimerDrawFilterEdges2.start(PAN_UPDATE);
				IsDrawFilterEdges2 = true;
			}
			setCursor(filterCursor());
			break;
		case LEFT_BAND:
        case RIGHT_BAND:
            setCursor(Qt::SizeHorCursor);
            if(!TimerDrawFilterEdges.isActive())
            {
                TimerDrawFilterEdges.start(PAN_UPDATE);
                IsDrawFilterEdges = true;
            }
			break;
		case LEFT_BAND2:
		case RIGHT_BAND2:
			setCursor(Qt::SizeHorCursor);
			if(!TimerDrawFilterEdges2.isActive())
			{
				TimerDrawFilterEdges2.start(PAN_UPDATE);
				IsDrawFilterEdges2 = true;
			}
			break;
		case WATERFALL:
			setCursor(Qt::CrossCursor);
			if(IsVisibleInfo)
			{
				if(IsWindow)
				{
					Num = ((MovePosX - sPosZoomPan - dPosZoomPan)*SampleRate/2.0)/(sScaleRuleX + dScaleRuleX) - (sDDSFreq + dDDSFreq - sPosZoomPan - dPosZoomPan)*SampleRate/2.0 + SampleRate/2.0;
                    StrNum = freqToStr(Num);
					cursor_font->draw(MovePosX + 10*ScaleWindowX, MovePosY + 15*ScaleWindowY, "VFO: "+StrNum+" Hz", Qt::white);
				}
			}

			drawCrosshair();
			break;
		case ZOOMER:
			setCursor(Qt::PointingHandCursor);
			break;
		default:
			setCursor(Qt::CrossCursor);
			break;
		}
	}
	else
	{
		switch(ActionObject)
		{
		case PRESS_LEFT_RULE:
			setCursor(Qt::ClosedHandCursor);
			break;
		case PRESS_RIGHT_RULE:
			setCursor(Qt::SplitHCursor);
			break;
		case PRESS_LEFT_DBM:
			setCursor(Qt::ClosedHandCursor);
			break;
		case PRESS_RIGHT_DBM:
			setCursor(Qt::SplitVCursor);
			break;
		case PRESS_LEFT_GRID:
			setCursor(Qt::CrossCursor);
			if(IsVisibleInfo)
			{
				if(IsWindow)
				{
					Num = ((MovePosX - sPosZoomPan - dPosZoomPan)*SampleRate/2.0)/(sScaleRuleX + dScaleRuleX) - (sDDSFreq + dDDSFreq - sPosZoomPan - dPosZoomPan)*SampleRate/2.0 + SampleRate/2.0;
                    StrNum = freqToStr(Num);
					cursor_font->draw(MovePosX + 10*ScaleWindowX, MovePosY + 15*ScaleWindowY, "VFO: "+StrNum+" Hz", Qt::white);
					if(MovePosY > (posRule))
					{
						Num = (MovePosY-(posRule))*(sLenDbmY+dLenDbmY)/(1.0 - (posRule)) + (sOffsetDbm+dOffsetDbm) + dbLabelShift;
						StrNum = QString("%1").arg(Num, 0, 'f', 1);
						cursor_font->draw(MovePosX + 10*ScaleWindowX, MovePosY - 15*ScaleWindowY, StrNum + " dBm", Qt::white);
					}
				}
			}
			drawCrosshair();
			break;
		case PRESS_RIGHT_GRID:
			setCursor(Qt::CrossCursor);
			if(IsVisibleInfo)
			{
				if(IsWindow)
				{
					Num = ((MovePosX - sPosZoomPan - dPosZoomPan)*SampleRate/2.0)/(sScaleRuleX + dScaleRuleX) - (sDDSFreq + dDDSFreq - sPosZoomPan - dPosZoomPan)*SampleRate/2.0 + SampleRate/2.0;
                    StrNum = freqToStr(Num);
					cursor_font->draw(MovePosX + 10*ScaleWindowX, MovePosY + 15*ScaleWindowY, "VFO: "+StrNum+" Hz", Qt::white);
					if(MovePosY > (posRule))
					{
						Num = (MovePosY-(posRule))*(sLenDbmY+dLenDbmY)/(1.0 - (posRule)) + (sOffsetDbm+dOffsetDbm) + dbLabelShift;
						StrNum = QString("%1").arg(Num, 0, 'f', 1);
						cursor_font->draw(MovePosX + 10*ScaleWindowX, MovePosY - 15*ScaleWindowY, StrNum + " dBm", Qt::white);
					}
				}
			}
			drawCrosshair();
			break;
		case PRESS_LEFT_CF:
		case PRESS_LEFT_CF2:
			setCursor(filterCursor());
			break;
		case PRESS_RIGHT_CF:
			if(IsVisibleInfo)
			{
				if(IsWindow)
				{
                    Num = ((sFilter + dFilter)*SampleRate/2.0);
                    StrNum = freqToStr(Num);
                    DrawInfo(MovePosX + 10*ScaleWindowX, MovePosY + 15*ScaleWindowY, "Fiter: "+StrNum+" Hz", Qt::white);
				}
			}

			setCursor(filterCursor());
			break;
		case PRESS_RIGHT_CF2:
			if(IsVisibleInfo)
			{
				if(IsWindow)
				{
                    Num = ((sFilter2 + dFilter2)*SampleRate/2.0);
                    StrNum = freqToStr(Num);
                    DrawInfo(MovePosX + 10*ScaleWindowX, MovePosY + 15*ScaleWindowY, "Fiter2: "+StrNum+" Hz", Qt::white);
				}
			}

			setCursor(filterCursor());
			break;
		case PRESS_LEFT_BF:
		case PRESS_LEFT_BF2:
			setCursor(filterCursor());
			break;
		case PRESS_RIGHT_BF:
			if(IsVisibleInfo)
			{
				if(IsWindow)
				{
                    Num = ((sFilter + dFilter)*SampleRate/2.0);
                    StrNum = freqToStr(Num);
                    DrawInfo(MovePosX + 10*ScaleWindowX, MovePosY + 1.5*oy10, "Fiter: "+StrNum+" Hz", Qt::white);

                    Num = ((sBandPassHigh + dBandPassHigh)*SampleRate/2.0);
                    StrNum = freqToStr(Num);
                    DrawInfo(MovePosX + 10*ScaleWindowX, MovePosY - 1.5*oy10, "High: "+StrNum+" Hz", Qt::white);

                    Num = ((sBandPassLow + dBandPassLow)*SampleRate/2.0);
                    StrNum = freqToStr(Num);
                    DrawInfo(MovePosX + 10*ScaleWindowX, MovePosY - oy30, "Low: "+StrNum+" Hz", Qt::white);
				}
			}
			setCursor(filterCursor());
			break;
		case PRESS_RIGHT_BF2:
			if(IsVisibleInfo)
			{
				if(IsWindow)
				{
                    Num = ((sFilter2 + dFilter2)*SampleRate/2.0);
                    StrNum = freqToStr(Num);
                    DrawInfo(MovePosX + 10*ScaleWindowX, MovePosY + 1.5*oy10, "Fiter2: "+StrNum+" Hz", Qt::white);

                    Num = ((sBandPassHigh2 + dBandPassHigh2)*SampleRate/2.0);
                    StrNum = freqToStr(Num);
                    DrawInfo(MovePosX + 10*ScaleWindowX, MovePosY - 1.5*oy10, "High: "+StrNum+" Hz", Qt::white);

                    Num = ((sBandPassLow2 + dBandPassLow2)*SampleRate/2.0);
                    StrNum = freqToStr(Num);
                    DrawInfo(MovePosX + 10*ScaleWindowX, MovePosY - oy30, "Low: "+StrNum+" Hz", Qt::white);
				}
			}
			setCursor(filterCursor());
			break;
		case PRESS_LEFT_BF_LEFT:
        case PRESS_LEFT_BF_RIGHT:
            setCursor(Qt::SizeHorCursor);
            break;
		case PRESS_LEFT_BF_LEFT2:
			setCursor(Qt::SizeHorCursor);
			if(IsVisibleInfo)
			{
				if(IsWindow)
				{
                    Num = ((sBandPassHigh2 + dBandPassHigh2)*SampleRate/2.0);
                    StrNum = freqToStr(Num);
                    DrawInfo(MovePosX + 10*ScaleWindowX, MovePosY + 1.5*oy10, "High: "+StrNum+" Hz", Qt::white);

                    Num = ((sBandPassLow2 + dBandPassLow2)*SampleRate/2.0);
                    StrNum = freqToStr(Num);
                    DrawInfo(MovePosX + 10*ScaleWindowX, MovePosY - 1.5*oy10, "Low: "+StrNum+" Hz", Qt::white);
				}
			}
			break;
		case PRESS_LEFT_BF_RIGHT2:
			setCursor(Qt::SizeHorCursor);
			if(IsVisibleInfo)
			{
				if(IsWindow)
				{
                    Num = ((sBandPassHigh2 + dBandPassHigh2)*SampleRate/2.0);
                    StrNum = freqToStr(Num);
                    DrawInfo(MovePosX + 10*ScaleWindowX, MovePosY + 1.5*oy10, "High: "+StrNum+" Hz", Qt::white);

                    Num = ((sBandPassLow2 + dBandPassLow2)*SampleRate/2.0);
                    StrNum = freqToStr(Num);
                    DrawInfo(MovePosX + 10*ScaleWindowX, MovePosY - 1.5*oy10, "Low: "+StrNum+" Hz", Qt::white);
				}
			}
			break;
		case ZOOMER_PRESS:
			setCursor(Qt::PointingHandCursor);
			break;
		default:
			break;
		}
	}
}

void Panarama::SetStepGrid()
{
	for(int i = 0; i < STEP_GRID_DDS_SIZE; i++)
	{
		if(((sScaleRuleX + dScaleRuleX)*StepGridDDSHz[i]*width()/SampleRate) >= STEP_FREQ_PIX_WIDTH)
		{
			GridStep = (double)StepGridDDSHz[i]*2.0/SampleRate;
			StepNum = StepGridDDSHz[i]/1000000.0;
			if(StepGridDDSHz[i] >= 1000)
				PrecisionNum = 3;
			else if(StepGridDDSHz[i] >= 100)
				PrecisionNum = 4;
			else if(StepGridDDSHz[i] >= 10)
				PrecisionNum = 5;
			else
				PrecisionNum = 6;

			break;
		}
	}
}

void Panarama::SetStepDbm()
{
	if(txFix)
	{
		stepDb = 10;		// TX spectrum: grid every 10 dB
		StepDbm = 10;
		return;
	}
	int font_height;
	if(dbm_font)
	{
		font_height = dbm_font->height();
	}
	else
	{
		QFontMetrics fm(this->font());
		font_height = fm.height();
	}


	float glFontH = (font_height*4.0f/height())*(1.0/(1.0 - posRule))*(sLenDbmY + dLenDbmY);
	float glMinStepDb = 1.2f*glFontH;

	for(int i = 0; i < (STEP_DB_SIZE-1); i++)
	{
		if((glMinStepDb > StepDb[i]) && (glMinStepDb < StepDb[i+1]))
		{
			stepDb = StepDb[i+1];
			break;
		}
	}
	if(stepDb < 5)
		stepDb = 5;			// labels every 5 dB at least
	StepDbm = stepDb;
}

void Panarama::FilterEdges()
{
	OBJECTS Obj = LastPosObject;
	if(Obj == LEFT_BAND || Obj == RIGHT_BAND)
	{
		if(AlphaColor < 200)
		{
			AlphaColor += 25;
			isUpdate = true;
		}
	}
	else
	{
		if(IsPressFilterEdges)
		{
			;
		}
		else if(AlphaColor > 0)
		{
			AlphaColor -= 25;
			if(AlphaColor < 0)
				AlphaColor = 0;
			isUpdate = true;
		}
		else
		{
			IsDrawFilterEdges = false;
			TimerDrawFilterEdges.stop();
			isUpdate = true;
		}
	}
}

void Panarama::FilterEdges2()
{
	OBJECTS Obj = LastPosObject;
	if(Obj == LEFT_BAND2 || Obj == RIGHT_BAND2)
	{
		if(AlphaColor2 < 200)
		{
			AlphaColor2 += 25;
			isUpdate = true;
		}
	}
	else
	{
		if(IsPressFilterEdges2)
		{
			;
		}
		else if(AlphaColor2 > 0)
		{
			AlphaColor2 -= 25;
			if(AlphaColor2 < 0)
				AlphaColor2 = 0;
			isUpdate = true;
		}
		else
		{
			IsDrawFilterEdges2 = false;
			TimerDrawFilterEdges2.stop();
			isUpdate = true;
		}
	}
}

void Panarama::DbmPos()
{
	OBJECTS Obj = LastPosObject;
	if(Obj == DB_PANEL && !IsPressFilterEdges)
	{
		if(AlphaColorDbm < 0.7)
		{
			AlphaColorDbm += 0.05;
			isUpdate = true;
		}
	}
	else
	{
		if(AlphaColorDbm > 0.4)
			AlphaColorDbm -= 0.05;
		else
			TimerDbmPos.stop();
		isUpdate = true;
	}
}

void Panarama::FilterPos()
{
	OBJECTS Obj = LastPosObject;
	if(Obj == MAIN_FILTER && !IsPressFilterEdges)
	{
		if(AlphaColorCF < 0.7)
		{
			AlphaColorCF += 0.09;
			isUpdate = true;
		}
	}
	else
	{
        if(AlphaColorCF > 0.009)
		{
			AlphaColorCF -= 0.09;
			isUpdate = true;
		}
		else
			TimerFilterPos.stop();
	}
}

void Panarama::Filter2Pos()
{
	OBJECTS Obj = LastPosObject;
	if(Obj == MAIN_FILTER2 && !IsPressFilterEdges2)
	{
		if(AlphaColorCF2 < 0.8)
		{
			AlphaColorCF2 += 0.09;
			isUpdate = true;
		}
	}
	else
	{
		if(AlphaColorCF2 > 0.0)
		{
			AlphaColorCF2 -= 0.09;
			isUpdate = true;
		}
		else
			TimerFilter2Pos.stop();
	}
}

void Panarama::PichPos()
{
	OBJECTS Obj = LastPosObject;
	if(Obj == PITCH && !IsPressFilterEdges)
	{
		if(AlphaColorPich < 200)
		{
			AlphaColorPich += 25;
			isUpdate = true;
		}
	}
	else
	{
		if(AlphaColorPich > 0)
		{
			AlphaColorPich -= 25;
			if(AlphaColorPich < 0)
				AlphaColorPich = 0;
			isUpdate = true;
		}
		else
			TimerPichPos.stop();
	}
}

void Panarama::PichPos2()
{
	OBJECTS Obj = LastPosObject;
	if(Obj == PITCH2 && !IsPressFilterEdges2)
	{
		if(AlphaColorPich2 < 200)
		{
			AlphaColorPich2 += 25;
			isUpdate = true;
		}
	}
	else
	{
		if(AlphaColorPich2 > 0)
		{
			AlphaColorPich2 -= 25;
			if(AlphaColorPich2 < 0)
				AlphaColorPich2 = 0;
			isUpdate = true;
		}
		else
			TimerPichPos2.stop();
	}
}

void Panarama::DrawInfo(GLdouble X, GLdouble Y, QString Str, QColor color)
{
	info_font->draw(X, Y - 4*ScaleWindowY, Str, color);
}

// the pointer in the spectrum / waterfall area: the long cursor lines (Options -> cursor) and
// the small cross, in the colour of the active receiver when there are two
void Panarama::drawCrosshair()
{
	const QColor faint = QColor::fromRgbF(1.0, 1.0, 1.0, 0.3);
	if(Cursor == VERTICAL || Cursor == CROSS)
		ctx.line(QPointF(MovePosX, 1.0), QPointF(MovePosX, -1.0), -0.7, faint);
	if(Cursor == HORIZONTAL || Cursor == CROSS)
		ctx.line(QPointF(-1.0, MovePosY), QPointF(1.0, MovePosY), -0.7, faint);
	// v331: the small cross at the pointer is the system one now (Qt::CrossCursor: drawn by
	// Windows, it follows the mouse at once; the cross drawn in the frame came with the frame
	// rate and the latency of the video card - a slow tablet showed it lagging behind the mouse)
}

void Panarama::DrawWaterfall()
{
	// the waterfall comes from the device frames (BS0, the frames of SDR-Micron, the remote
	// server); without them (not started yet) nothing is drawn: the area shows the background
	// (the old empty sound card waterfall textures were transparent)
	if(spectrumFramePeriod > 0)
		drawDeviceWaterfall();
}

void Panarama::UpdateLevels()
{
	if(--last_update > 0)
		return;

	last_update = 20;

	waterfall_mode = pPanOpt->ui.cbWfMode->currentIndex() + 2;	// the list: the colour maps only

	AUTO_LEVEL lvl;

	if(!pPanOpt->ui.chbStopWhenTx->isChecked() && TRxMode==TX)
		lvl = MULTIHAND;
	else
		lvl = (AUTO_LEVEL)pPanOpt->ui.cbAutoLevel->currentIndex();

	if(waterfall_mode >= 2 && waterfall_mode != wfLutMode)
		buildWfLut(waterfall_mode);

	// Waterfall colour scale - its own, independent of the panorama scale and of the level mode
	// (always "semi-automatic"):
	//   bottom (black): follows the noise floor of the visible part automatically; Brightness
	//   (sbWfMinOffset, dB) is the user's correction - black lies that many dB below the noise,
	//   0 = black on the noise, positive = brighter, negative = darker.
	//   top: absolute - the bin power (dB of the scale labels) that reaches the top colour is
	//   -Contrast dB (Contrast 0..100, saved): Contrast 30 = a signal of -30 dB is the top
	//   colour; higher = more contrast. At least 10 dB above the bottom.
	(void)lvl;
	const float wfBright = pPanOpt->ui.sbWfMinOffset->value();
	if(spectrumFramePeriod > 0 && wfNoiseVisValid)
		level_min = wfNoiseVis - wfBright;	// the noise of the visible part (not the minimum)
	else
		level_min = LowDb - wfBright;
	level_max = -(float)pPanOpt->ui.sbWfMaxOffset->value() - dbLabelShift;
	if(level_max - level_min < 10.0f)
		level_max = level_min + 10.0f;

	level_range = level_max - level_min;
	level_multiplier = (float)levels_count / level_range;	// was an integer division
}

// Colour table of a colour map: the control points are spread evenly over the table and
// interpolated linearly (as in SDR++)
void Panarama::buildWfLut(int mode)
{
	int m = qBound(0, mode - 2, WF_COLOR_MAP_COUNT - 1);
	const WfColorMap &cm = WF_COLOR_MAPS[m];
	for(int i = 0; i < WF_LUT_SIZE; i++)
	{
		double pos = (double)i / (WF_LUT_SIZE - 1) * (cm.count - 1);
		int a = qBound(0, (int)floor(pos), cm.count - 1);
		int b = qMin(a + 1, cm.count - 1);
		double t = pos - a;
		for(int c = 0; c < 3; c++)
		{
			int sh = 16 - 8*c;
			double va = (cm.rgb[a] >> sh) & 0xFF;
			double vb = (cm.rgb[b] >> sh) & 0xFF;
			wfLut[i][c] = (unsigned char)qRound(va + (vb - va)*t);
		}
	}
	wfLutMode = mode;
}

inline void Panarama::GetRGB(float Value, GLubyte *red, GLubyte *green, GLubyte *blue)
{	
	const int color_max = 255;

	if(waterfall_mode >= 2)
	{
		// colour map: below the black point the first colour, above the top the last one
		if(wfLutMode != waterfall_mode)
			buildWfLut(waterfall_mode);
		float t = (Value - level_min) / (level_max - level_min);
		int i = (int)(t * (WF_LUT_SIZE - 1) + 0.5f);
		i = qBound(0, i, WF_LUT_SIZE - 1);
		*red = wfLut[i][0];
		*green = wfLut[i][1];
		*blue = wfLut[i][2];
		return;
	}

	if(waterfall_mode == 1)
	{
		Value -= level_min;

		if(Value < 0)
		{
			*red = 0;
			*green = 0;
			*blue = 0;
			return;
		}

		int hue256x6;

		if(Value > level_range)
			hue256x6 = levels_count;
		else
			hue256x6 = Value * level_multiplier;

		int reason = hue256x6 / 256;
		int X = hue256x6 % 256;

		switch (reason){
		case 0:
			*red = 0;
			*green = 0;
			*blue = X;
			break;
		case 1:
			*red = 0;
			*green = X;
			*blue = color_max;
			break;
		case 2:
			*red = 0;
			*green = color_max;
			*blue = color_max - X;
			break;
		case 3:
			*red = X;
			*green = color_max;
			*blue = 0;
			break;
		case 4:
			*red = color_max;
			*green = color_max - X;
			*blue = 0;
			break;
		case 5:
		default:
			*red = color_max;
			*green = 0;
			*blue = color_max - X;
			break;
		}
		return;
	}
	else
	{
		Value -= level_min;

		if(Value < 0)
		{
			*red = 0;
			*green = 0;
			*blue = 0;
			return;
		}

		QColor HSV = pPanOpt->pColorWFgrad->getColor();
		int h,s,v;
		HSV.getHsv(&h,&s,&v);

		int lvl;

		if(Value > level_range)
			lvl = levels_count;
		else
			lvl = Value * level_multiplier;

		lvl = lvl / 3;

		if(lvl < 256)
			HSV.setHsv(h, 255, lvl);
		else
		{
			int col = (lvl - 256);
			HSV.setHsv(h, col, 255);
		}
		int r, g, b;

		HSV.getRgb(&r, &g, &b);
		*red = r;
		*green = g;
		*blue = b;
		return;
	}
}

// ======================= device band scope frames (BS0) =======================

// ---- even pace: USB delivers the frames with a jitter of several ms (and they are picked
// up by a 21 ms timer); they are queued and shown on a smooth clock that follows the
// measured frame period. Each frame is shown once - no line is repeated or dropped.
void Panarama::setFramePacing(int nominalMs)
{
	paceP = qBound(10, nominalMs, 500);
	paceJ = 3.0;
	paceValid = false;
	paceOdd = 0;
	setSpectrumFramePeriod(nominalMs);
}

void Panarama::setWaterfallLinePeriod(int ms)
{
	wfLinePeriodMs = qMax(0, ms);
	wfAccN = 0;
	wfAccMs = 0.0;
	wfCarryMs = 0.0;
	isUpdate = true;
}

// Frames that make one waterfall line (a line is closed when its time is nearer to the
// line period than to one more frame)
int Panarama::wfFramesPerLine() const
{
	if(wfLinePeriodMs <= 0 || spectrumFramePeriod <= 0)
		return 1;
	return qMax(1, qRound((double)wfLinePeriodMs / spectrumFramePeriod));
}

void Panarama::SetDeviceFrame(const float *db, double centerHz, double spanHz, int rate, qint64 arrivalMs, float levelCompDb, float gainDb)
{
	qint64 now = paceNowMs();
	if(arrivalMs <= 0 || arrivalMs > now)
		arrivalMs = now;

	// measured period and jitter (gaps = skipped frames are not counted)
	// v402: the remote mode - the period is the server's (its frame header), not measured: the
	// frames come over the network in bursts, and three odd intervals in a row set paceP to one
	// of them - the waterfall speed and its time scale jumped to impossible values
	if(remotePacing && remoteFrameMs > 0)
	{
		paceP = remoteFrameMs;
		paceOdd = 0;
	}
	else if(paceLastArr > 0)
	{
		double iv = (double)(arrivalMs - paceLastArr);
		if(iv > 0.6*paceP && iv < 1.6*paceP)
		{
			paceP += 0.05*(iv - paceP);
			paceJ += 0.05*(fabs(iv - paceP) - paceJ);
			paceOdd = 0;
		}
		else if(iv > 3.0 && iv < 1000.0 && ++paceOdd >= 3)
		{
			paceP = iv;						// the period really changed (other rate or speed)
			paceOdd = 0;
			paceValid = false;
		}
	}
	paceLastArr = arrivalMs;
	paceP = qBound(10.0, paceP, 500.0);
	// delay USB -> here (reader timer), peak with a slow decay
	double lag = (double)(now - arrivalMs);
	paceLag = qMax(lag, paceLag - 0.02*(paceLag - lag));

	// show time: the previous one + one period, pulled gently to arrival + safety delay
	double delay = qMin(paceLag + 2.5*paceJ + 4.0, 250.0);
	double ideal = arrivalMs + delay;
	double play;
	if(!paceValid || devQueue.size() >= 6 || fabs(paceNext + paceP - ideal) > paceP + 40.0)
	{
		play = ideal;						// start / resynchronise
		paceValid = true;
		if(devQueue.size() >= 6)
			devQueue.clear();
	}
	else
	{
		play = paceNext + paceP;
		play += 0.05*(ideal - play);
	}
	paceNext = play;

	PendingFrame pf;
	pf.db.assign(db, db + BUFF_SIZE);
	pf.centerHz = centerHz;
	pf.spanHz = spanHz;
	pf.rate = rate;
	pf.comp = levelCompDb;
	pf.gain = gainDb;
	pf.arrMs = arrivalMs;
	pf.playMs = play;
	devQueue.push_back(std::move(pf));

	if(remotePacing && remoteFrameMs > 0)
	{
		if(spectrumFramePeriod != remoteFrameMs)
			setSpectrumFramePeriod(remoteFrameMs);	// v402: exact, the time scale steady
	}
	else if(spectrumFramePeriod > 0 && fabs(paceP - spectrumFramePeriod) >= 3.0)
		setSpectrumFramePeriod(qRound(paceP));	// smoothing time constants follow the real rate
	// shown on the next panorama tick (releaseDeviceFrames), never two frames per redraw
}

// One frame per panorama tick at most (each frame = one waterfall line); a frame is due when
// its show time is nearer to this tick than to the next one
void Panarama::releaseDeviceFrames()
{
	if(remotePacing)
	{
		// the remote mode: the frames of the server come unevenly (the periods of the device do not
		// divide its 66.7 ms, the network): a buffer of about one frame, released on an even clock
		// of the ticks at the measured mean period - not by the arrival times. Ran dry: it fills
		// again; more than three waiting: one more out (as the web client, on the screen refresh)
		const qint64 nowMs = paceNowMs();
		const double dt = rpLast > 0 ? (double)(nowMs - rpLast) : (double)fps;
		rpLast = nowMs;
		if(devQueue.empty())
		{
			rpStarted = false;
			return;
		}
		if(!rpStarted)
		{
			if(devQueue.size() < 2)
				return;
			rpStarted = true;
			rpAcc = paceP;
		}
		else
			rpAcc += dt;
		if(rpAcc + fps/2.0 < paceP)
			return;
		rpAcc = qBound(0.0, rpAcc - paceP, paceP);
		for(int k = 0; k < (devQueue.size() > 3 ? 2 : 1); k++)
		{
			PendingFrame &q = devQueue.front();
			curFramePlayMs = (double)nowMs;
			applyDeviceFrame(q.db.data(), q.centerHz, q.spanHz, q.rate, q.comp, q.gain);
			devQueue.pop_front();
		}
		return;
	}
	if(devQueue.empty())
		return;
	double now = (double)paceNowMs();
	PendingFrame &pf = devQueue.front();
	if(pf.playMs > now + fps/2.0)
		return;
	curFramePlayMs = pf.playMs;
	applyDeviceFrame(pf.db.data(), pf.centerHz, pf.spanHz, pf.rate, pf.comp, pf.gain);
	devQueue.pop_front();
}

// Smooth scrolling: a new line starts one line above its place (hidden) and slides down
// during one frame period, on the even clock of the frames; 0 = in place
double Panarama::wfScrollShift() const
{
	if(spectrumFramePeriod <= 0 || !WF_SMOOTH_SCROLL)
		return 0.0;
	double t = ((double)paceNowMs() - wfLineMs) / paceP;
	return qBound(0.0, 1.0 - t, 1.0);
}

void Panarama::applyDeviceFrame(const float *db, double centerHz, double spanHz, int rate, float comp, float gain)
{
	levelComp = comp;		// the ATT / LNA compensation belongs to the frame (the level it was made with)
	DevFrame &f = devLast;
	f.lin.resize(BUFF_SIZE);
	for(int i = 0; i < BUFF_SIZE; i++)
	{
		f.db[i] = db[i] + DEV_DISPLAY_REF_DB;
		f.lin[i] = (float)pow(10.0, f.db[i] / 10.0);
	}
	f.centerHz = centerHz;
	f.spanHz = spanHz;
	f.rate = qBound(0, rate, 5);
	f.timeMs = wfClock.elapsed();
	f.valid = true;
	// Noise model from the low percentiles (between stations even on a busy band).
	// Exponential noise power: p10 = mean - 9.77 dB, p30 = mean - 4.48 dB (p30 - p10 = 5.3 dB);
	// a smaller difference means smoother noise (averaging in the FPGA): spread < 1.
	std::vector<float> tmp(f.db);
	std::nth_element(tmp.begin(), tmp.begin() + BUFF_SIZE/10, tmp.end());
	float p10 = tmp[BUFF_SIZE/10];
	std::nth_element(tmp.begin(), tmp.begin() + BUFF_SIZE*3/10, tmp.end());
	float p30 = tmp[BUFF_SIZE*3/10];
	float spread = qBound(0.2f, (p30 - p10)/5.3f, 2.0f);
	float mean = p30 + 4.48f*spread;
	f.noiseDb = mean;
	// A new RF gain (ATT / LNA step): the held levels move at once (not the TX spectrum) - by the
	// change of the noise floor really measured between the last frame of the old gain and this
	// one, not by the nominal step: the attenuator does not act on the receiver's own noise (the
	// floor falls less than the step) and the LNA gain depends on the frequency. The measured
	// change is limited to the direction of the step and 1.5 x its size + 3 dB.
	if(!txFix)
	{
		if(gainValid && fabs(gain - lastGain) > 0.01f)
		{
			const float dn = gain - lastGain;
			float d = dn;
			if(noiseRefValid)
			{
				const float lim = 1.5f*fabs(dn) + 3.0f;
				d = (dn < 0.0f) ? qBound(-lim, mean - noiseRef, 0.0f) : qBound(0.0f, mean - noiseRef, lim);
			}
			shiftLevels(d);
			noiseRefValid = false;			// the reference starts again at the new gain
		}
		lastGain = gain;
		gainValid = true;
		// noise floor at this gain: a short average of the frames (less frame-to-frame scatter)
		if(!noiseRefValid)
		{
			noiseRef = mean;
			noiseRefValid = true;
		}
		else
			noiseRef += 0.3f * (mean - noiseRef);
	}
	devCache[f.rate] = f;
	// the model follows slowly, so the filled areas do not flicker
	if(wfFillDb < -149.0f)
	{
		wfFillDb = mean;
		wfFillSpread = spread;
	}
	else
	{
		wfFillDb += 0.1f * (mean - wfFillDb);
		wfFillSpread += 0.1f * (spread - wfFillSpread);
	}
	smoothDeviceFrame();

	// noise floor for ATT Auto: as AutosetDbm (20th percentile of the visible smoothed bins,
	// at least 1024), in the dB of the scale without the compensation
	if(!txFix && !(TRxMode == RX && rxHoldActive()) && devSm.valid && (int)devSm.db.size() == BUFF_SIZE)
	{
		const int MIN_STAT_BINS = 1024;
		double f0, f1;
		viewRangeHz(&f0, &f1);
		double bw = devSm.spanHz / BUFF_SIZE;
		int j0 = (int)floor((f0 - devSm.centerHz)/bw) + BUFF_SIZE/2;
		int j1 = (int)ceil((f1 - devSm.centerHz)/bw) + BUFF_SIZE/2 - 1;
		if(j1 - j0 + 1 < MIN_STAT_BINS)
		{
			int c = (j0 + j1)/2;
			j0 = c - MIN_STAT_BINS/2;
			j1 = j0 + MIN_STAT_BINS - 1;
		}
		j0 = qBound(0, j0, BUFF_SIZE - 1);
		j1 = qBound(j0, j1, BUFF_SIZE - 1);
		std::vector<float> v(devSm.db.begin() + j0, devSm.db.begin() + j1 + 1);
		int m = (int)v.size();
		std::nth_element(v.begin(), v.begin() + m/5, v.end());
		floorBin = v[m/5];
		floorBinValid = true;
		floorDb = v[m/5] + 3.0f * f.rate - DEV_DISPLAY_REF_DB;
		floorGain = gain;
		floorSerial++;
	}

	dbLabelShift = 3.0f * f.rate - DEV_DISPLAY_REF_DB + levelComp;	// true dBFS = FPGA scale + 3 * rate (+ ATT/LNA compensation)
	txFixLevels();			// TX spectrum: the fixed scale follows the label shift
	devNewFrame = true;
	newWfFrame = true;
	// TrxCnt counts 100 ms steps (TX_TO_RX_TIME), whatever the frame rate
	trxAccMs += qMax(1, spectrumFramePeriod);
	while(trxAccMs >= 100.0)
	{
		++TrxCnt;
		trxAccMs -= 100.0;
	}
	isUpdate = true;
}

// The RF gain changed by d dB (ATT / LNA): every held level moves with it, so the noise floor
// stays at its place on the screen and the automatics have nothing to correct
void Panarama::shiftLevels(float d)
{
	if(devSm.valid)
	{
		for(size_t i = 0; i < devSm.db.size(); i++)
			devSm.db[i] += d;
		devSm.noiseDb += d;
	}
	const float k = (float)pow(10.0, d / 10.0);
	for(int r = 0; r < 6; r++)
		if(devCache[r].valid)
		{
			for(size_t i = 0; i < devCache[r].db.size(); i++)
				devCache[r].db[i] += d;
			for(size_t i = 0; i < devCache[r].lin.size(); i++)
				devCache[r].lin[i] *= k;
			devCache[r].noiseDb += d;
		}
	for(int i = 0; i < NUM_MEANE_BUFF; i++)
	{
		MeanMin[i] += d;
		MeanMax[i] += d;
	}
	LowDb += qRound(d);
	HighDb += qRound(d);
	sOffsetDbm += d;
	SaveOffsetDbm = sOffsetDbm + dOffsetDbm;
	if(wfNoiseVisValid)
		wfNoiseVis += d;
	if(wfFillDb > -149.0f)
		wfFillDb += d;
	SetStepDbm();
	isUpdate = true;
}

bool Panarama::takeNoiseFloor(double *db, float *gain)
{
	if(floorSerial == floorTaken)
		return false;
	floorTaken = floorSerial;
	*db = floorDb;
	*gain = floorGain;
	return true;
}

int Panarama::smoothSettleFrames() const
{
	if(iirAlpha >= 0.999f || iirAlpha <= 0.0f)
		return 0;
	return qBound(0, (int)ceil(log(0.1) / log(1.0 - iirAlpha)), 30);
}

// Absolute frequency range of the screen (left edge, right edge)
void Panarama::viewRangeHz(double *f0, double *f1)
{
	double z = sScaleRuleX + dScaleRuleX;
	double p = sPosZoomPan + dPosZoomPan;
	double t1 = p;
	double x0 = t1 + (-1.0 - t1)/z;
	double x1 = t1 + ( 1.0 - t1)/z;
	double dds = GetDDSFreq();
	*f0 = dds + x0*SampleRate/2.0;
	*f1 = dds + x1*SampleRate/2.0;
}

double Panarama::viewCenterHz()
{
	double f0, f1;
	viewRangeHz(&f0, &f1);
	return (f0 + f1)/2.0;
}

double Panarama::viewCentreOffsetHz()
{
	double z = sScaleRuleX + dScaleRuleX;
	double p = sPosZoomPan + dPosZoomPan;
	return (z > 0.0 ? p*(1.0 - 1.0/z) : 0.0)*SampleRate/2.0;
}

double Panarama::viewSpanHz()
{
	double f0, f1;
	viewRangeHz(&f0, &f1);
	return f1 - f0;
}

// Screen x (-1..1) of an absolute frequency: the mapping of the filter, the grid, the frequency
// scale, the mouse and (device frames) the spectrum line and the waterfall
double Panarama::screenXForHz(double f)
{
	double z = sScaleRuleX + dScaleRuleX;
	double p = sPosZoomPan + dPosZoomPan;
	double t1 = p;
	double x = (f - GetDDSFreq())*2.0/SampleRate;
	return t1 + z*(x - t1);
}

// Value of a frame for the frequency range [fa, fb] of a screen pixel: the maximum of all
// bins the pixel touches (also when the pixel is narrower than a bin - then it shows the
// bin it lies in). A narrow carrier is never lost; zoomed in, a bin becomes a step.
// False if the pixel centre is outside the frame.
bool Panarama::sampleFrame(const DevFrame &fr, double fa, double fb, float *val)
{
	if(!fr.valid)
		return false;
	double binw = fr.spanHz/BUFF_SIZE;
	// bin j is CENTRED on centerHz + (j - 2048) * binw (protocol 3.2): it covers j - 0.5 .. j + 0.5
	double ja = (fa - fr.centerHz)/binw + BUFF_SIZE/2 + 0.5;
	double jb = (fb - fr.centerHz)/binw + BUFF_SIZE/2 + 0.5;
	double jc = (ja + jb)/2.0;
	if(jc < 0.0 || jc >= BUFF_SIZE)
		return false;
	int i0 = qBound(0, (int)floor(ja), BUFF_SIZE-1);
	int i1 = qBound(0, (int)ceil(jb) - 1, BUFF_SIZE-1);
	if(i1 < i0)
		i1 = i0;
	float m = fr.db[i0];
	for(int i = i0 + 1; i <= i1; i++)
		if(fr.db[i] > m)
			m = fr.db[i];
	*val = m;
	return true;
}

// Spectrum smoothing (SR) in the frequency domain of the frames, so that retuning, panning and
// zooming do not restart it: the smoothed frame is moved (and resampled when the band scope
// rate changed) to the frequencies of the new frame, then averaged with it.
// Every frame goes into the spectrum smoothing (more frames = less noise at the same SR time)
int Panarama::smChainCount() const
{
	return 1;
}

// TX spectrum (DUP off): two curves. The spectrum = the POWER average over TX_AVG_TAU (the
// average shape: the frequency response of the microphone and the equalizer); the peak hold
// line = the highest level of every bin, rising at once and falling TX_PEAK_FALL dB/s (the
// width of the signal, the splatter). Both in the frequencies of the TX frame (fixed in TX).
static const double TX_AVG_TAU = 2.5;			// s
static const double TX_PEAK_FALL = 10.0;		// dB/s
void Panarama::txSmoothFrame()
{
	const DevFrame &nf = devLast;
	if(!txAvgValid || (int)txAvgLin.size() != BUFF_SIZE || (int)nf.lin.size() != BUFF_SIZE ||
	   txAvgCenter != nf.centerHz || txAvgSpan != nf.spanHz)
	{
		txAvgLin = nf.lin;
		txPeakDb = nf.db;
		txAvgCenter = nf.centerHz;
		txAvgSpan = nf.spanHz;
		txAvgMs = nf.timeMs;
		txAvgValid = true;
		devSm = nf;
		devPeak = nf;
		return;
	}
	double dt = qBound(1.0, (double)(nf.timeMs - txAvgMs), 500.0) / 1000.0;
	txAvgMs = nf.timeMs;
	// TONE / 2 TONE: 0.15 s average, the peak line = the spectrum (not drawn)
	float a = (float)(dt / ((txFast ? 0.15 : TX_AVG_TAU) + dt));
	float fall = txFast ? 1000.0f : (float)(TX_PEAK_FALL * dt);
	devSm = nf;
	devPeak = nf;
	for(int i = 0; i < BUFF_SIZE; i++)
	{
		txAvgLin[i] += a * (nf.lin[i] - txAvgLin[i]);
		devSm.db[i] = (float)(10.0 * log10(txAvgLin[i] + 1e-30));
		float p = txPeakDb[i] - fall;
		txPeakDb[i] = (nf.db[i] > p) ? nf.db[i] : p;
		devPeak.db[i] = txPeakDb[i];
	}
}

void Panarama::smoothDeviceFrame()
{
	if(txFix)
	{
		txSmoothFrame();			// the TX spectrum: power average + peak hold
		return;
	}
	txAvgValid = false;
	devPeak.valid = false;
	const DevFrame &nf = devLast;
	int k = smChainCount();
	if(k != smChains)
	{
		smChains = k;
		smPhase = 0;
	}
	int phase = smPhase;
	smPhase = (smPhase + 1) % smChains;
	if(phase != 0)
		return;						// this frame: waterfall only
	if(TRxMode == RX && rxHoldActive())
		return;						// just back from TX: the restored smoothed spectrum stays
	DevFrame &devSm_ = devSm;
	if(!devSm_.valid || iirAlpha >= 1.0f || IsChangedFilter)
	{
		devSm_ = nf;
		return;
	}
	if(devSm_.centerHz != nf.centerHz || devSm_.spanHz != nf.spanHz)
	{
		DevFrame moved = nf;			// bins without old data start from the new frame
		double binNew = nf.spanHz/BUFF_SIZE;
		double binOld = devSm_.spanHz/BUFF_SIZE;
		for(int k = 0; k < BUFF_SIZE; k++)
		{
			double fa = nf.centerHz + (k - BUFF_SIZE/2 - 0.5)*binNew;	// lower edge of bin k
			double ja = (fa - devSm_.centerHz)/binOld + BUFF_SIZE/2 + 0.5;
			double jb = ja + binNew/binOld;
			if(ja < 0.0 || jb > BUFF_SIZE)
				continue;
			int i0 = qBound(0, (int)floor(ja), BUFF_SIZE-1);
			int i1 = qBound(i0, (int)ceil(jb) - 1, BUFF_SIZE-1);
			float m = devSm_.db[i0];
			for(int i = i0 + 1; i <= i1; i++)
				if(devSm_.db[i] > m)
					m = devSm_.db[i];
			moved.db[k] = m;
		}
		devSm_ = moved;
	}
	for(int j = 0; j < BUFF_SIZE; j++)
		devSm_.db[j] += iirAlpha * (nf.db[j] - devSm_.db[j]);
	devSm_.centerHz = nf.centerHz;
	devSm_.spanHz = nf.spanHz;
	devSm_.rate = nf.rate;
	devSm_.noiseDb = nf.noiseDb;
	devSm_.timeMs = nf.timeMs;
	devSm_.valid = true;
}

// Mean power of the frame over [fa, fb], every bin weighted by the part of it the pixel covers
// (exact resampling of the spectrum onto the screen grid). False if the pixel centre is outside.
bool Panarama::sampleFrameAvg(const DevFrame &fr, double fa, double fb, float *val)
{
	if(!fr.valid || (int)fr.lin.size() != BUFF_SIZE)
		return false;
	double binw = fr.spanHz/BUFF_SIZE;
	// bin j is CENTRED on centerHz + (j - 2048) * binw (protocol 3.2): it covers j - 0.5 .. j + 0.5
	double ja = (fa - fr.centerHz)/binw + BUFF_SIZE/2 + 0.5;
	double jb = (fb - fr.centerHz)/binw + BUFF_SIZE/2 + 0.5;
	double jc = (ja + jb)/2.0;
	if(jc < 0.0 || jc >= BUFF_SIZE)
		return false;
	ja = qBound(0.0, ja, (double)BUFF_SIZE);
	jb = qBound(ja, jb, (double)BUFF_SIZE);
	if(jb - ja < 1e-9)
	{
		*val = fr.db[qBound(0, (int)ja, BUFF_SIZE-1)];
		return true;
	}
	int i0 = (int)floor(ja);
	int i1 = qMin(BUFF_SIZE-1, (int)ceil(jb) - 1);
	double sum = 0.0;
	for(int i = i0; i <= i1; i++)
	{
		double cover = qMin(jb, (double)(i + 1)) - qMax(ja, (double)i);
		if(cover > 0.0)
			sum += cover * fr.lin[i];
	}
	*val = (float)(10.0 * log10(sum / (jb - ja) + 1e-30));
	return true;
}

// One pixel of synthetic receiver noise: exponential power around the measured mean,
// scaled by the measured spread
float Panarama::noiseSample()
{
	// mean power of k independent bins (k = bins per waterfall pixel, as in the real data)
	int k = (wfNoiseBins >= 1.5f) ? 2 : 1;
	double p = 0.0;
	for(int j = 0; j < k; j++)
	{
		quint32 r = wfNoiseRand;
		r ^= r << 13;
		r ^= r >> 17;
		r ^= r << 5;
		wfNoiseRand = r;
		double u = (r + 0.5) / 4294967296.0;
		p += -log(u);
	}
	return wfFillDb + wfFillSpread * (float)(10.0 * log10(p / k));
}

// n screen pixels between f0 and f1: from the newest frame; where it does not reach, from
// the newest cached frame of another rate; else the noise floor (no black areas)
void Panarama::composeView(float *out, int n, double f0, double f1, bool smoothed, bool average)
{
	const DevFrame &first = smoothed ? devSm : devLast;
	double w = (f1 - f0)/n;
	if(average && devLast.valid)
		wfNoiseBins = (float)(w / (devLast.spanHz/BUFF_SIZE));	// bins per pixel
	qint64 now = wfClock.elapsed();
	for(int i = 0; i < n; i++)
	{
		double fa = f0 + i*w;
		double fb = fa + w;
		float v;
		if(average ? sampleFrameAvg(first, fa, fb, &v) : sampleFrame(first, fa, fb, &v))
		{
			out[i] = v;
			continue;
		}
		bool done = false;
		for(int r = 0; r < 6 && !done; r++)
		{
			if(r == devLast.rate || !devCache[r].valid || now - devCache[r].timeMs > DEV_CACHE_MAX_AGE_MS)
				continue;
			if(average ? sampleFrameAvg(devCache[r], fa, fb, &v) : sampleFrame(devCache[r], fa, fb, &v))
			{
				out[i] = v;
				done = true;
			}
		}
		if(!done)
			out[i] = noiseSample();
	}
}

// Spectrum line for the visible window, one point per pixel, from the smoothed frame
// (smoothing lives in the frequencies of the frames - see smoothDeviceFrame)
void Panarama::updateDeviceSpectrum()
{
	int n = qBound(16, width(), BUFF_SIZE);
	double f0, f1;
	viewRangeHz(&f0, &f1);
	bool viewChanged = (n != devKeyN || f0 != devKeyF0 || f1 != devKeyF1);
	if(viewChanged || devNewFrame)
	{
		composeView(devSmooth.data(), n, f0, f1, true, false);
		// TX spectrum: the peak hold line for the same pixels
		txPeakN = 0;
		if(txFix && devPeak.valid)
		{
			if((int)txPeakView.size() < n)
				txPeakView.resize(BUFF_SIZE);
			double w = (f1 - f0)/n;
			for(int i = 0; i < n; i++)
			{
				float v;
				double fa = f0 + i*w;
				txPeakView[i] = sampleFrame(devPeak, fa, fa + w, &v) ? v : -200.0f;
			}
			txPeakN = n;
		}
		devNewFrame = false;
		devKeyN = n;
		devKeyF0 = f0;
		devKeyF1 = f1;
	}
	memcpy(pSpBuff, devSmooth.data(), n*sizeof(float));
	memcpy(pBuff, devSmooth.data(), n*sizeof(float));
	SizeSpBuff = n;
	Step = 2.0/n;
}

// Waterfall from device frames: every frame gives 1..3 lines (Speed Slow/Normal/Fast),
// made for the visible window and remembered with their frequency range. Between two
// frames of the same range the lines are dithered; they are spread over the frame period.
void Panarama::writeWaterfallFrameLines()
{
	bool stopWhenTx = pPanOpt->ui.chbStopWhenTx->isChecked();
	bool run = IsStart && ((IsMoveUpdate && ((TrxCnt>TX_TO_RX_TIME) || !stopWhenTx) && (TRxMode==RX)) || (!stopWhenTx && (TRxMode==TX)));

	if(newWfFrame)
	{
		newWfFrame = false;
		if(run)
			emitWfLines(wfLinesTotal);		// the previous frame's lines not shown yet

		// the new line: WF_DATA texels at screen resolution around the screen centre (wider
		// than the screen), then the synthetic noise strip
		double v0, v1;
		viewRangeHz(&v0, &v1);
		int screenN = qBound(16, width(), WF_DATA);
		double texHz = (v1 - v0)/screenN;
		double c = (v0 + v1)/2.0;
		wfNewN = WF_DATA;
		wfNewF0 = c - texHz*WF_DATA/2.0;
		wfNewF1 = c + texHz*WF_DATA/2.0;
		composeView(wfNew.data(), WF_DATA, wfNewF0, wfNewF1, false, true);
		for(int i = WF_DATA; i < BUFF_SIZE; i++)
			wfNew[i] = noiseSample();

		// WR below the top: the line is the power mean of the frames of its period (less noise,
		// no repeated lines); a change of the view starts a new line. The time a line closed
		// late or early (whole frames) is carried to the next one: the mean rate is exact
		if(wfLinePeriodMs > 0)
		{
			if(wfAccN == 0 || wfAccF0 != wfNewF0 || wfAccF1 != wfNewF1 || (int)wfAcc.size() != BUFF_SIZE)
			{
				const bool sameLineView = (wfAccF0 == wfNewF0 && wfAccF1 == wfNewF1);
				wfAcc.assign(BUFF_SIZE, 0.0);
				wfAccMs = (wfAccN == 0 && sameLineView) ? wfCarryMs : 0.0;
				wfAccN = 0;
				wfAccF0 = wfNewF0;
				wfAccF1 = wfNewF1;
			}
			for(int i = 0; i < BUFF_SIZE; i++)
				wfAcc[i] += pow(10.0, wfNew[i] / 10.0);
			wfAccN++;
			wfAccMs += qMax(1, spectrumFramePeriod);
			if(wfAccMs + spectrumFramePeriod/2.0 < wfLinePeriodMs)
				return;						// the line is not complete yet
			for(int i = 0; i < BUFF_SIZE; i++)
				wfNew[i] = (float)(10.0 * log10(wfAcc[i] / wfAccN));
			{
				const double P = qMax(1, spectrumFramePeriod);
				wfCarryMs = qBound(-P, wfAccMs - wfLinePeriodMs, P/2.0);
			}
			wfAccN = 0;
			wfAccMs = 0.0;
		}

		bool sameView = wfOldValid && wfNewN == wfTgtN && wfNewF0 == wfTgtF0 && wfNewF1 == wfTgtF1;
		if(sameView)
		{
			wfOld = wfTarget;
			wfOldN = wfTgtN; wfOldF0 = wfTgtF0; wfOldF1 = wfTgtF1;
		}
		else
		{
			wfOld = wfNew;				// no dithering across a change of the view
			wfOldN = wfNewN; wfOldF0 = wfNewF0; wfOldF1 = wfNewF1;
		}
		wfTarget = wfNew;
		wfTgtN = wfNewN; wfTgtF0 = wfNewF0; wfTgtF1 = wfNewF1;
		wfOldValid = true;
		wfLinesTotal = 1;				// one line per frame: the speed is the frame rate
		wfLinesDone = 0;
		wfFrameTime = wfClock.elapsed();
	}
	if(!run || wfLinesDone >= wfLinesTotal)
		return;
	qint64 due = 1 + (wfClock.elapsed() - wfFrameTime) * wfLinesTotal / qMax(1, spectrumFramePeriod);
	emitWfLines((int)qMin<qint64>(due, wfLinesTotal));
}

// Write lines wfLinesDone+1 .. upTo of the current frame into the waterfall textures
void Panarama::emitWfLines(int upTo)
{
	int n = BUFF_SIZE;				// data part + noise strip
	if(wfTgtN <= 0)
	{
		wfLinesDone = upTo;
		return;
	}
	while(wfLinesDone < upTo)
	{
		int k = ++wfLinesDone;
		if(k >= wfLinesTotal)
			memcpy(BufWf, wfTarget.data(), n*sizeof(float));
		else
		{
			// Dithered interpolation: every pixel is taken from the old or the new frame,
			// the new one with probability k/lines (keeps the real noise statistics)
			quint32 threshold = (quint32)((double)k / wfLinesTotal * 4294967295.0);
			quint32 r = wfRand;
			for(int i = 0; i < n; i++)
			{
				r ^= r << 13;
				r ^= r >> 17;
				r ^= r << 5;
				BufWf[i] = (r < threshold) ? wfTarget[i] : wfOld[i];
			}
			wfRand = r;
		}

		// next line of the waterfall
		wfLineMs = curFramePlayMs;			// it slides in on the clock of its frame
		IndxSubTexture++;
		if(IndxSubTexture >= IMAGE_LEN)
			IndxSubTexture = 0;
		CntLinesTexture++;
		if(CntLinesTexture >= IMAGE_LEN * WF_TEX_H_CNT)
			CntLinesTexture = 0;
		NumLineTextures = CntLinesTexture / IMAGE_LEN;
		wfRowF0[CntLinesTexture] = wfTgtF0;
		wfRowF1[CntLinesTexture] = wfTgtF1;
		wfRowN[CntLinesTexture] = wfTgtN;
		if(wfRowsWritten < IMAGE_LEN * WF_TEX_H_CNT)
			wfRowsWritten++;
		wfRowsTotal++;
		{
			// the raw line for recolouring
			qint16 *dst = &wfRaw[(size_t)CntLinesTexture * WF_TEX_W_CNT * IMAGE_LEN];
			for(int j = 0; j < WF_TEX_W_CNT * IMAGE_LEN; j++)
				dst[j] = (qint16)qBound(-32000.0f, BufWf[j]*100.0f, 32000.0f);
		}
		pan3dCapture(BufWf);				// 3D panorama: the history gets the same line

		MakeSubTexture();					// the coloured line (pNewLineImage)
		if(wfRhi)
			wfRhi->setRow(CntLinesTexture, (const uchar *)pNewLineImage, WF_TEX_W_CNT * IMAGE_LEN,
			              wfTgtN, wfTgtF0, wfTgtF1, true);
	}
}

// True if a waterfall line is due now (the panorama timer then requests a redraw)
bool Panarama::wfLinesPending() const
{
	if(spectrumFramePeriod <= 0 || wfLinesDone >= wfLinesTotal)
		return false;
	qint64 due = 1 + (wfClock.elapsed() - wfFrameTime) * wfLinesTotal / spectrumFramePeriod;
	return due > wfLinesDone;
}

// Waterfall of device frames: every line is drawn at its own frequency range, so zoom,
// pan and retune move the history correctly. Where no line has data: noise floor colour.
void Panarama::drawDeviceWaterfall()
{
	if(wfRecolorPending)
	{
		wfRecolorPending = false;
		recolorWaterfall();
	}
	writeWaterfallFrameLines();

	const double px = ScaleWindowY;
	// 3D panorama: the upper part of the area is the 3D picture, the waterfall starts below it
	const int    hPx3d = pan3dHeightPx();
	const double top3d = posRule - (RULE_HEIGH-1)*ScaleWindowY + px;	// upper edge of the area
	const double top = posRule - (RULE_HEIGH-1)*ScaleWindowY - hPx3d*px;	// newest line: [top, top + px]
	// smooth scrolling: everything is still 'shift' above its place; the part above the
	// newest line's place is cut off (linear texture filtering gives the sub-pixel motion)
	const double yClip = top + px;
	// the waterfall on QRhi (WfRhi, AetherSDR method): one quad from the newest line's top to
	// the bottom, at the depth of the old quads; it glides by itself (the smooth scroll), the
	// lines keep their frequency ranges, a B-spline between them
	if(wfRhi)
	{
		double v0, v1;
		viewRangeHz(&v0, &v1);
		// one texture row per screen pixel (the widget's pixels times the display scale)
		const int areaPx = qMax(1, (int)floor((yClip + 1.0)/px*devicePixelRatioF() + 0.5));
		wfRhi->setFrame(v0, v1, wfRowsWritten, CntLinesTexture, (float)yClip, -1.0f, -0.001f, areaPx);
		WfRhi *w = wfRhi;
		ctx.custom([w](QRhi *r, QRhiResourceUpdateBatch *u, QRhiRenderTarget *rt, int samples) { w->prepare(r, u, rt, samples); },
		           [w](QRhiCommandBuffer *cb, const QRhiViewport &vp) { w->draw(cb, vp); });
	}
	if(hPx3d > 0)
	{
		if(pan3dStacked())
			drawPan3DStack(top3d, hPx3d);
		else
			drawPan3D(top3d, hPx3d);
	}
}

// ======================= 3D panorama (after deskHPSDR) =======================

void Panarama::set3D(bool on)
{
	if(on == pan3dOn)
		return;
	pan3dOn = on;
	if(on)
	{
		pan3d->clear();					// a new history (deskHPSDR clears it too)
		pan3dStack->clear();
		pan3dNextMs = 0.0;
		pan3dImgW = pan3dImgH = 0;		// black until the first picture
		pan3dImgNew = false;
	}
	isUpdate = true;
}

// The 3D part takes 40 % of the waterfall area (deskHPSDR); not when either part would be
// lower than 24 pixels, and only with the device frames (the waterfall of MicronSDR)
int Panarama::pan3dHeightPx() const
{
	if(!pan3dOn || spectrumFramePeriod <= 0 || ScaleWindowY <= 0.0)
		return 0;
	const double top = posRule - (RULE_HEIGH-1)*ScaleWindowY + ScaleWindowY;
	int area = (int)floor((top + 1.0)/ScaleWindowY + 0.5);
	int h = area*40/100;
	if(h < 24 || area - h < 24)
		return 0;
	return h;
}

// A new waterfall line: into the history at most 16 times per second (deskHPSDR: 16 Hz)
void Panarama::pan3dCapture(const float *line)
{
	if(!pan3dOn || wfTgtN <= 0)
		return;
	const double interval = 1000.0/Pan3D::TARGET_HZ;
	double now = (double)wfClock.elapsed();
	if(pan3dNextMs <= 0.0)
		pan3dNextMs = now;
	if(now + 0.5 < pan3dNextMs)
		return;
	do
		pan3dNextMs += interval;			// missed captures are skipped, the phase is kept
	while(pan3dNextMs <= now);
	if(pan3dStacked())
	{
		pan3dStack->addRow(line, wfTgtN, BUFF_SIZE - wfTgtN, wfTgtF0, wfTgtF1,
		                   wfNoiseVisValid ? wfNoiseVis : NAN);
		pan3dRowMs = now;
	}
	else
		pan3d->addRow(line, wfTgtN, BUFF_SIZE - wfTgtN, wfTgtF0, wfTgtF1);
}

bool Panarama::pan3dStacked() const
{
	return pPanOpt->cb3dStyle->currentIndex() == 1;
}

// The 3D picture between yTop and hPx pixels below it, and the receiver marker in it
void Panarama::drawPan3D(double yTop, int hPx)
{
	const int W = width();
	const double px = ScaleWindowY;
	const double yBot = yTop - hPx*px;

	// what the worker should draw: this size, the screen frequencies, the waterfall colours
	if(waterfall_mode >= 2)
	{
		if(wfLutMode != waterfall_mode)
			buildWfLut(waterfall_mode);
		Pan3D::View v;
		v.w = W;
		v.h = hPx;
		viewRangeHz(&v.f0, &v.f1);
		v.low = level_min;
		v.high = level_max;
		memcpy(v.lut, wfLut, sizeof(v.lut));
		pan3d->setView(v);
	}

	// the picture of the worker: opaque, at the depth of the waterfall
	const rgl::Context::DrawState saved = ctx.drawState();
	ctx.setBlend(false);
	if(pan3dImgNew && pan3dImgW > 0 && pan3dImgH > 0 &&
	   (int)pan3dImg.size() >= pan3dImgW*pan3dImgH*4)
	{
		if(!pan3dTex)
		{
			pan3dTex = ctx.texNew();
			ctx.texSampling(pan3dTex, false);		// nearest: one texel per pixel
		}
		ctx.texImage(pan3dTex, pan3dImgW, pan3dImgH, pan3dImg.data());	// row 0 = the top
		pan3dTexW = pan3dImgW;
		pan3dTexH = pan3dImgH;
		pan3dImgNew = false;
	}
	if(pan3dTex && pan3dImgW > 0 && pan3dImgH > 0)
		ctx.texRect(pan3dTex, -1.0, yBot, 1.0, yTop, -0.001, 0.0, 1.0, 1.0, 0.0);
	else
		ctx.fillRect(-1.0, yBot, 1.0, yTop, -0.001, Qt::black);
	ctx.setDrawState(saved);
	drawPan3DMarker(yTop, hPx);
}

// Receiver marker: a triangle at the front edge of the 3D part pointing into the history
// (deskHPSDR; its perspective line is not drawn - the triangle shows the tuning)
void Panarama::drawPan3DMarker(double yTop, int hPx)
{
	const int W = width();
	const double px = ScaleWindowY;
	int freq = GetFilter() + (isRitOn ? getRitValue() : 0);
	if(Mode == CWL || Mode == CWU || Mode == FDV)
		freq += pitchVal;					// the CW signal / FreeDV centre, as the pitch / zero line
	const double z = sScaleRuleX + dScaleRuleX;
	const double p = sPosZoomPan + dPosZoomPan;
	const double xs = p + z*(freq*2.0/SampleRate - p);	// as draw_filter_center
	const double mx = (xs + 1.0)/ScaleWindowX;			// pixels
	if(mx < 0.0 || mx > W - 1.0)
		return;
	const double triW = 12.0, triH = 9.0;
	const double markY = hPx;							// pixels from the top of the 3D part
	auto X = [&](double xp) { return -1.0 + xp*ScaleWindowX; };
	auto Y = [&](double yp) { return yTop - yp*px; };
	// a white triangle under the 3D picture, over everything
	const rgl::Context::DrawState saved = ctx.drawState();
	ctx.setDepthTest(false);
	ctx.setBlend(true);
	ctx.fillTri(QPointF(X(mx - triW/2.0), Y(markY)), QPointF(X(mx + triW/2.0), Y(markY)),
	            QPointF(X(mx), Y(markY - triH)), -0.002, Qt::white);
	ctx.setDrawState(saved);
}

// The Stacked 3D panorama (after AetherSDR 3DSS) between yTop and hPx pixels below it: the
// geometry from Pan3DStack (pixels of the area), drawn back to front - each row its curtain
// (a triangle strip) and its crest line, blended
void Panarama::drawPan3DStack(double yTop, int hPx)
{
	const int W = width();
	const double px = ScaleWindowY;
	if(waterfall_mode >= 2 && wfLutMode != waterfall_mode)
		buildWfLut(waterfall_mode);

	Pan3DStack::Params p;
	p.w = W;
	p.h = hPx;
	viewRangeHz(&p.f0, &p.f1);
	p.rangeDb = (float)qBound(20, HighDb - LowDb, 160);	// the dB range of the panorama
	p.floorOffsetDb = (float)pPanOpt->sb3dFloor->value();
	p.gain = pPanOpt->sb3dGain->value();
	p.spanPct = pPanOpt->sb3dSpan->value();
	p.phase = qBound(0.0, ((double)wfClock.elapsed() - pan3dRowMs) * Pan3DStack::TARGET_HZ / 1000.0, 1.0);
	p.lut = wfLut;
	p.lutN = WF_LUT_SIZE;
	p.lutToken = wfLutMode;
	p.bg[0] = p.bg[1] = p.bg[2] = 0.0f;
	pan3dStack->build(p, pan3dMesh);

	// the area: its background (opaque), then the rows back to front: the curtains and the
	// antialiased lines, blended; no depth test (the drawing order is the depth)
	const rgl::Context::DrawState saved = ctx.drawState();
	ctx.setDepthTest(false);
	ctx.setBlend(false);
	const double yBot = yTop - hPx*px;
	ctx.fillRect(-1.0, yBot, 1.0, yTop, -0.001, QColor::fromRgbF(p.bg[0], p.bg[1], p.bg[2], 1.0));
	if(!pan3dMesh.rows.empty())
	{
		// pixels of the area (x right, y down) -> the panorama's coordinates
		// (the rows wider than the screen run off its left and right edges only)
		auto toNdc = [&](const std::vector<float> &xy, std::vector<float> &xyz) {
			const size_t n = xy.size()/2;
			xyz.resize(n*3);
			const float sx = (float)ScaleWindowX, sy = (float)px, y0 = (float)yTop;
			for(size_t i = 0; i < n; i++)
			{
				xyz[3*i] = -1.0f + xy[2*i]*sx;
				xyz[3*i + 1] = y0 - xy[2*i + 1]*sy;
				xyz[3*i + 2] = -0.001f;
			}
		};
		toNdc(pan3dMesh.curtXY, pan3dCurtXyz);
		toNdc(pan3dMesh.lineXY, pan3dLineXyz);
		ctx.setBlend(true);
		for(size_t i = 0; i < pan3dMesh.rows.size(); i++)
		{
			const Pan3DStack::Mesh::Row &r = pan3dMesh.rows[i];
			if(r.curtCount > 0)
				ctx.arrays(rgl::Context::TriStrip, pan3dCurtXyz.data() + 3*r.curtFirst, 3,
				           pan3dMesh.curtRGBA.data() + 4*r.curtFirst, 4, r.curtCount, Qt::white);
			if(r.lineCount > 0)
				ctx.arrays(rgl::Context::LineStrip, pan3dLineXyz.data() + 3*r.lineFirst, 3,
				           pan3dMesh.lineRGBA.data() + 4*r.lineFirst, 4, r.lineCount, Qt::white, 1.0, true);
		}
	}
	ctx.setDrawState(saved);
	drawPan3DMarker(yTop, hPx);
}

// All the waterfall lines with the current palette and levels, from their raw levels (as SDR++
// does on a palette change); lines not written yet stay empty
void Panarama::recolorWaterfall()
{
	last_update = 1;						// the levels with the new Brightness / Contrast now
	UpdateLevels();
	waterfall_mode = pPanOpt->ui.cbWfMode->currentIndex() + 2;
	buildWfLut(waterfall_mode);
	const int W = WF_TEX_W_CNT * IMAGE_LEN;
	if(wfRhi)
	{
		// the QRhi waterfall: every written line again with the new colours
		std::vector<GLubyte> line((size_t)W * NUM_COLOR);
		for(int ring = 0; ring < IMAGE_LEN * WF_TEX_H_CNT; ring++)
		{
			if(wfRowN[ring] <= 0)
				continue;
			const qint16 *src = &wfRaw[(size_t)ring * W];
			GLubyte *dst = line.data();
			for(int x = 0; x < W; x++, dst += NUM_COLOR)
			{
				if(src[x] == WF_RAW_EMPTY)
				{
					dst[0] = dst[1] = dst[2] = dst[3] = 0;
					continue;
				}
				GetRGB(src[x]*0.01f, &dst[0], &dst[1], &dst[2]);
				dst[3] = 255;
			}
			wfRhi->setRow(ring, line.data(), W, wfRowN[ring], wfRowF0[ring], wfRowF1[ring], false);
		}
	}
	isUpdate = true;
}

void Panarama::MakeSubTexture()
{
	for (int j = 0; j < IMAGE_LEN * 8; j++)
	{
		GetRGB(BufWf[j], &pNewLineImage[j][0], &pNewLineImage[j][1], &pNewLineImage[j][2]);
		pNewLineImage[j][3]=255;
	}
}

// The receiving levels at the start of a transmission (see RxLevelSnap)
void Panarama::rxLevelsSave()
{
	rxSnap.offDb = sOffsetDbm + dOffsetDbm;
	rxSnap.lenDb = sLenDbmY + dLenDbmY;
	memcpy(rxSnap.mMin, MeanMin, sizeof(rxSnap.mMin));
	memcpy(rxSnap.mMax, MeanMax, sizeof(rxSnap.mMax));
	rxSnap.cnt = CntMeaneBuff;
	rxSnap.begin = CntBegin;
	rxSnap.lowDb = LowDb;
	rxSnap.highDb = HighDb;
	rxSnap.wfNoise = wfNoiseVis;
	rxSnap.wfNoiseValid = wfNoiseVisValid;
	rxSnap.sm = devSm;
	rxSnap.valid = true;
}

// End of the transmission: the receiving levels back immediately; the automatics and the
// spectrum smoothing skip the first frames (rxHoldActive)
void Panarama::rxLevelsRestore()
{
	txDupFix = false;
	if(!rxSnap.valid)
		return;
	rxSnap.valid = false;
	sOffsetDbm = rxSnap.offDb;
	dOffsetDbm = 0.0;
	sLenDbmY = rxSnap.lenDb;
	dLenDbmY = 0.0;
	SaveOffsetDbm = sOffsetDbm;
	SaveLenDbmY = sLenDbmY;
	PosYNum = oy2_5/(1.0-posRule)*SaveLenDbmY;
	pPanOpt->PanOption.OffsetDbm = sOffsetDbm;
	pPanOpt->PanOption.LenDbm = sLenDbmY;
	memcpy(MeanMin, rxSnap.mMin, sizeof(rxSnap.mMin));
	memcpy(MeanMax, rxSnap.mMax, sizeof(rxSnap.mMax));
	CntMeaneBuff = rxSnap.cnt;
	CntBegin = rxSnap.begin;
	LowDb = rxSnap.lowDb;
	HighDb = rxSnap.highDb;
	wfNoiseVis = rxSnap.wfNoise;
	wfNoiseVisValid = rxSnap.wfNoiseValid;
	devSm = rxSnap.sm;
	SetStepDbm();
	rxHold = true;
	rxHoldTimer.start();
	isUpdate = true;
}

bool Panarama::rxHoldActive()
{
	const qint64 RX_HOLD_MS = 300;
	if(rxHold && rxHoldTimer.elapsed() >= RX_HOLD_MS)
		rxHold = false;
	return rxHold;
}

void Panarama::AutosetDbm()
{
	if(rxHoldActive())
		return;						// just back from TX: the restored levels stay
	if(pPanOpt->ui.chbStopWhenTx->isChecked())
		if(TrxCnt < TX_TO_RX_TIME)
			return;

	// transmission with the receiver on the screen (DUP on, "Stop when TX" off): the automatic
	// levels keep working (the TX relay lowers the noise floor); not with the TX spectrum
	const bool txAuto = autoLevelsInTx();
	if(!IsMoveUpdate && !txAuto)
		return;

	if(TRxMode == TX && !txAuto)
		return;

	if(!IsStart)
		return;

	// v390: the start of the radio - the frames of its first START_HOLD_MS (the ADC overload of
	// the start) do not go into the automatics: the levels stay at the start (dark) until then
	if(startHold)
	{
		const qint64 START_HOLD_MS = 1500;
		if(startHoldTimer.elapsed() < START_HOLD_MS)
			return;
		startHold = false;
		startFill = true;
	}

	// Device frames: min / max of the raw bins (not of the screen pixels, which are maxima of
	// several bins) of the VISIBLE part only. The band scope is wider than the screen: strong
	// stations beside the screen would raise the maximum (quiet parts get dark) and the filter
	// slopes at the band scope edges would lower the minimum (the panorama sinks). At least
	// MIN_STAT_BINS bins around the screen centre are used, so a deep zoom stays stable.
	if(spectrumFramePeriod > 0 && devLast.valid)
	{
		const int MIN_STAT_BINS = 1024;
		double f0, f1;
		viewRangeHz(&f0, &f1);
		double binw = devLast.spanHz / BUFF_SIZE;
		int i0 = (int)floor((f0 - devLast.centerHz)/binw) + BUFF_SIZE/2;
		int i1 = (int)ceil((f1 - devLast.centerHz)/binw) + BUFF_SIZE/2 - 1;
		if(i1 - i0 + 1 < MIN_STAT_BINS)
		{
			int c = (i0 + i1)/2;
			i0 = c - MIN_STAT_BINS/2;
			i1 = i0 + MIN_STAT_BINS - 1;
		}
		i0 = qBound(0, i0, BUFF_SIZE - 1);
		i1 = qBound(i0, i1, BUFF_SIZE - 1);
		// Panorama scale: from the SMOOTHED spectrum (what is shown, SR).
		// MeanMin = noise floor = the 20th percentile of the visible bins (stations above it do
		// not move it); MeanMax = the strongest signal ON THE SCREEN (only the visible bins).
		{
			const DevFrame &sm = (devSm.valid && (int)devSm.db.size() == BUFF_SIZE) ? devSm : devLast;
			double bw = sm.spanHz / BUFF_SIZE;
			int j0 = (int)floor((f0 - sm.centerHz)/bw) + BUFF_SIZE/2;
			int j1 = (int)ceil((f1 - sm.centerHz)/bw) + BUFF_SIZE/2 - 1;
			if(j1 - j0 + 1 < MIN_STAT_BINS)
			{
				int c = (j0 + j1)/2;
				j0 = c - MIN_STAT_BINS/2;
				j1 = j0 + MIN_STAT_BINS - 1;
			}
			int k0 = qBound(0, (int)floor((f0 - sm.centerHz)/bw) + BUFF_SIZE/2, BUFF_SIZE - 1);	// screen only
			int k1 = qBound(k0, (int)ceil((f1 - sm.centerHz)/bw) + BUFF_SIZE/2 - 1, BUFF_SIZE - 1);
			j0 = qBound(0, j0, BUFF_SIZE - 1);
			j1 = qBound(j0, j1, BUFF_SIZE - 1);
			std::vector<float> v(sm.db.begin() + j0, sm.db.begin() + j1 + 1);
			int m = (int)v.size();
			std::nth_element(v.begin(), v.begin() + m/5, v.end());
			MeanMin[CntMeaneBuff] = v[m/5];
			MeanMax[CntMeaneBuff] = *std::max_element(sm.db.begin() + k0, sm.db.begin() + k1 + 1);
			if(startFill)
			{
				// v390: the first frame after the start's hold: the means from it, not from the
				// frames of the overload
				startFill = false;
				for(int k = 0; k < NUM_MEANE_BUFF; k++)
				{
					MeanMin[k] = MeanMin[CntMeaneBuff];
					MeanMax[k] = MeanMax[CntMeaneBuff];
				}
			}
		}

		// noise level of the visible part for the waterfall colours: the same model as the
		// synthetic noise (low percentiles, so stations do not raise it); follows in ~0.5 s
		std::vector<float> vis(devLast.db.begin() + i0, devLast.db.begin() + i1 + 1);
		int n = (int)vis.size();
		std::nth_element(vis.begin(), vis.begin() + n/10, vis.end());
		float p10 = vis[n/10];
		std::nth_element(vis.begin(), vis.begin() + n*3/10, vis.end());
		float p30 = vis[n*3/10];
		float spread = qBound(0.2f, (p30 - p10)/5.3f, 2.0f);
		float noise = p30 + 4.48f*spread;
		if(!wfNoiseVisValid)
		{
			wfNoiseVis = noise;
			wfNoiseVisValid = true;
		}
		else
			wfNoiseVis += 0.05f * (noise - wfNoiseVis);
		// v393: the noise of this use, for the start of the next one (receiving only)
		if(TRxMode == RX)
		{
			lastNoiseDb = wfNoiseVis;
			lastNoiseValid = true;
		}
	}
	else
	{
		MeanMin[CntMeaneBuff] = GetMin(BufWf, BUFF_SIZE);
		MeanMax[CntMeaneBuff] = GetMax(BufWf, BUFF_SIZE);
	}
	if(++CntMeaneBuff >= NUM_MEANE_BUFF)
		CntMeaneBuff = 0;
	if(++CntBegin < NUM_MEANE_BUFF)
		CntBegin = NUM_MEANE_BUFF;

	float min;
	float max;
	if(CntBegin < NUM_MEANE_BUFF)
	{
		min = GetMean(MeanMin, CntBegin);
		max = GetMean(MeanMax, CntBegin);
	}
	else
	{
		min = GetMean(MeanMin, NUM_MEANE_BUFF);
		max = GetMean(MeanMax, NUM_MEANE_BUFF);
	}

	int hyst = pPanOpt->ui.sbHysteresis->value();
	if(min > (LowDb + hyst))
		LowDb++;
	if(min < (LowDb - hyst))
		LowDb--;
	if(max > (HighDb + hyst))
		HighDb++;
	if(max < (HighDb - hyst))
		HighDb--;

	// ---- Scale of the panorama (device frames). The stored levels are in the dB of the scale
	// labels (label = internal value + dbLabelShift), so -30 dB means the label -30.
	//   bottom: Auto, Semi-auto = the noise floor is "Min lvl offset" dB above the bottom
	//           (automatic); Manual = the stored bottom level
	//   top:    Auto = "Max lvl offset" dB above the strongest signal on the screen
	//           (automatic, at least AUTO_MIN_SPAN above the bottom); Semi-auto, Manual = the
	//           stored top level
	// Automatic edges: dragging the scale is a temporary correction, the automatics bring it
	// back. Stored edges: dragging the scale sets them (levelsFromDrag), saved on exit.
	if(spectrumFramePeriod <= 0)
		return;
	{
		static bool movB = false, movT = false;
		const double AUTO_MIN_SPAN = 30.0;
		const int mode = pPanOpt->ui.cbAutoLevel->currentIndex();
		const double oMin = pPanOpt->ui.sbSpMinOffset->value();
		const double oMax = pPanOpt->ui.sbSpMaxOffset->value();
		const double sh = dbLabelShift;
		const bool autoB = (mode != MULTIHAND);
		const bool autoT = (mode == ALL_AUTO);
		double aB = autoB ? (min - oMin) : (lvlBottomDb - sh);
		double aT;
		if(autoT)
		{
			aT = max + oMax;
			if(aT - aB < AUTO_MIN_SPAN)
				aT = aB + AUTO_MIN_SPAN;
		}
		else
			aT = lvlTopDb - sh;
		if(aT - aB < 10.0)
			aT = aB + 10.0;
		if(aT - aB > 200.0)
			aT = aB + 200.0;
		if(dOffsetDbm == 0.0 && dLenDbmY == 0.0)		// not while the user drags the scale
		{
			// automatic edge: starts when more than Hysteresis dB from its target, then goes
			// all the way, 20 % of the distance per step (40 steps/s), 0.1 .. 2 dB
			double hy = qMax(0.5, (double)pPanOpt->ui.sbHysteresis->value());
			auto step = [hy](double e, bool &mov) -> double {
				if(fabs(e) > hy) mov = true; else if(fabs(e) < 0.3) mov = false;
				if(!mov)
					return 0.0;
				double st = qBound(-2.0, e*0.2, 2.0);
				if(fabs(st) < 0.1)
					st = (fabs(e) < 0.1) ? e : (e > 0 ? 0.1 : -0.1);
				return st;
			};
			double B = sOffsetDbm, T = sOffsetDbm + sLenDbmY;
			double nB = autoB ? B + step(aB - B, movB) : aB;
			double nT = autoT ? T + step(aT - T, movT) : aT;
			if(nT - nB < 10.0)
				nT = nB + 10.0;
			if(fabs(nB - B) > 0.001 || fabs(nT - T) > 0.001)
			{
				sOffsetDbm = nB;
				sLenDbmY = nT - nB;
				SaveOffsetDbm = sOffsetDbm + dOffsetDbm;
				SaveLenDbmY = sLenDbmY + dLenDbmY;
				SetStepDbm();
				isUpdate = true;
			}
		}
	}
}

// Dragging the dB scale sets the stored levels: the top in Semi-auto and Manual, the bottom in
// Manual (in Auto the drag is only a temporary correction)
void Panarama::levelsFromDrag()
{
	if(TRxMode == TX)
		return;						// a drag during TX is not stored (the receive scale comes back)
	if(spectrumFramePeriod <= 0)
		return;
	int mode = pPanOpt->ui.cbAutoLevel->currentIndex();
	double B = sOffsetDbm + dOffsetDbm;
	double T = B + sLenDbmY + dLenDbmY;
	if(mode == WATERFALL_AUTO || mode == MULTIHAND)
		lvlTopDb = T + dbLabelShift;
	if(mode == MULTIHAND)
		lvlBottomDb = B + dbLabelShift;
}

float Panarama::GetMin(float *pBuff, int Size)
{
	float tmp = pBuff[0];
	for(int i = 1; i < Size; i++)
	{
		if(tmp > pBuff[i])
			tmp = pBuff[i];
	}
	return tmp;
}
float Panarama::GetMax(float *pBuff, int Size)
{
	float tmp = pBuff[0];
	for(int i = 1; i < Size; i++)
	{
		if(tmp < pBuff[i])
			tmp = pBuff[i];
	}
	return tmp;
}

// The mean of the Size values. (It summed from the 2nd value but divided by Size: the mean was
// 1/Size of the level too close to 0 dB - with 20 values and a floor about -120 dB, 6 dB too
// high, so the automatic bottom of the scale came 6 dB too close to the noise floor.)
float Panarama::GetMean(float *pBuff, int Size)
{
	if(Size <= 0)
		return 0.0f;
	float tmp = 0.0f;
	for(int i = 0; i < Size; i++)
		tmp += pBuff[i];
	tmp /= Size;
	return tmp;
}

void Panarama::SetPowerComp(int Index)
{
	// Fixed at "60 fps" (17 ms tick). The panorama is redrawn only when something changed
	// (new BS0 frame ~10/s, mouse, grid animation), so the CPU load does not depend on it;
	// the tick sets the smoothness of dragging, the delay of a new frame and the S-meter rate.
	Index = 2;
	TimerMeanBuff.stop();
	killTimer(TimerId);
	switch(Index)
	{
	case 0:
		fps = 60;
		TimerMeanBuff.start(60);
		TimerId = startTimer(60);
		emit changedFps(60);
		break;
	case 1:
		fps = 30;
		TimerMeanBuff.start(30);
		TimerId = startTimer(30);
		emit changedFps(30);
		break;
	case 2:
		fps = 17;
		TimerMeanBuff.start(17);
		TimerId = startTimer(17, Qt::PreciseTimer);	// even ticks: the frames are shown on them
		emit changedFps(17);
		break;
	default:
		break;
	}
	updateMeanBuff();
}

void Panarama::ChangedAlphaColorSp(int Val)
{
	isUpdate = true;
	int r,g,b,a;
	pPanOpt->pColorGradTop->getColor().getRgb(&r, &g, &b, &a);
	a = pPanOpt->ui.slSpGradSaturation->value();
	ColorTop.setRgb(r,g,b,a);

	pPanOpt->pColorGradBot->getColor().getRgb(&r, &g, &b, &a);
	a = pPanOpt->ui.slSpGradBrightness->value();
	ColorBot.setRgb(r,g,b,a);

	pPanOpt->pColorLineLines->getColor().getRgb(&r, &g, &b, &a);
	a = pPanOpt->ui.slTrancpSpectrum->value();
	ColorLine.setRgb(r,g,b,a);

	pPanOpt->pColorLineSpectrum->getColor().getRgb(&r, &g, &b, &a);
	a = pPanOpt->ui.slTrancpTop->value();
	ColorSp.setRgb(r,g,b,a);
}

void Panarama::SetTypeAutomatic(int Type)
{
	if(spectrumFramePeriod > 0 || Type != MULTIHAND)
	{
		if(IsMoveUpdate && !TimerAutosetDbm.isActive())
			TimerAutosetDbm.start(PAN_UPDATE);
	}
	else
		TimerAutosetDbm.stop();
}

void Panarama::SetSpectrumBuffer(float *pBuffer, int Size)
{
	isUpdate = true;
	int Offset = (int)((sFilter+dFilter) * 2048.0f);
	int Offset2 = (int)((sFilter2+dFilter2) * 2048.0f);
	for(int i = 0; i < BUFF_SIZE; i++)
	{
		if(TRxMode == TX)
		{
			if(TxVfo == 0)
			{
				pCircleBuff[CircleCnt][i] = pBuffer[(i-Offset)&0x0FFF] + CalibrateLevel;
			}
			else if(TxVfo == 1 && IsFilter2)
			{
				pCircleBuff[CircleCnt][i] = pBuffer[(i-Offset2)&0x0FFF] + CalibrateLevel;
			}
			else if(TxVfo == 1 && !IsFilter2 && (sFilter2 <= 1.0 && sFilter2 >= -1.0))
			{
				pCircleBuff[CircleCnt][i] = pBuffer[(i-Offset2)&0x0FFF] + CalibrateLevel;
			}
			else if(TxVfo == 1 && !IsFilter2 && (sFilter2 > 1.0 || sFilter2 < -1.0))
			{
				pCircleBuff[CircleCnt][i] = pBuffer[(i-Offset)&0x0FFF] + CalibrateLevel;
			}
			else if(TxVfo != 0 && (sFilter2 > 1.0 || sFilter2 < -1.0))
			{
				pCircleBuff[CircleCnt][i] = pBuffer[(i-Offset)&0x0FFF] + CalibrateLevel;
			}
			else
				pCircleBuff[CircleCnt][i] = pBuffer[(i-Offset)&0x0FFF] + CalibrateLevel;
		}
		else
			pCircleBuff[CircleCnt][i] = pBuffer[i] + CalibrateLevel;

		if(TRxMode == TX)
			continue;
	}

	if(++CntUpdateBuff > CIRCLE_BUFF_SIZE)
		CntUpdateBuff = CIRCLE_BUFF_SIZE;

	if(spectrumFramePeriod > 0)
	{
		// Device frames: exponential smoothing (continuous SR), the waterfall gets the raw frame
		const float *cur = pCircleBuff[CircleCnt];
		if(IsChangedFilter || !iirValid || iirAlpha >= 1.0f)
			memcpy(pBuff, cur, BUFF_SIZE*sizeof(float));
		else
			for(int i = 0; i < BUFF_SIZE; i++)
				pBuff[i] += iirAlpha * (cur[i] - pBuff[i]);
		iirValid = true;
		if((++TrxCnt>=TX_TO_RX_TIME && TRxMode==RX) || !pPanOpt->ui.chbStopWhenTx->isChecked())
			memcpy(wfNew.data(), cur, BUFF_SIZE*sizeof(float));
		newWfFrame = true;
		return;
	}

	if(!IsChangedFilter)
	{
		memset(pBuff, 0, BUFF_SIZE*sizeof(float));
		for(int i = 0; i < BUFF_SIZE; i++)
		{
			for(int j = 0; j < MeanBuff; j++)
				pBuff[i] += pCircleBuff[j][i];
			pBuff[i] /= MeanBuff;
		}
	}
	else
		memcpy(pBuff, pCircleBuff[CircleCnt], BUFF_SIZE*sizeof(float));

	if((++TrxCnt>=TX_TO_RX_TIME && TRxMode==RX) || !pPanOpt->ui.chbStopWhenTx->isChecked())
		memcpy(BufWf, pCircleBuff[CircleCnt], BUFF_SIZE*sizeof(float));

	if(++CircleCnt >= MeanBuff)		// was "> MeanBuff": the newest frame was missed once per cycle
		CircleCnt = 0;
}

void Panarama::SetDDSFreq(int Freq)
{
	isUpdate = true;
	int tmpFreq = Freq - SampleRate/2;
	if(bandNum == BAND2M && TRxMode == RX)
	{
		if(tmpFreq < BPF2_START)
		{
			int delta = BPF2_START - tmpFreq;
			sFreqFilter1 -= delta;
			dFreqFilter1 = 0;
			if(sFreqFilter1 > SampleRate/2)
				sFreqFilter1 = SampleRate/2;
			else if(sFreqFilter1 < -SampleRate/2)
				sFreqFilter1 = -SampleRate/2;
			sFilter = sFreqFilter1*2.0/SampleRate;
			dFilter = 0.0;
			SignalFilter = sFreqFilter1;
			sFreqDDS = -BPF2_START;
			dFreqDDS = 0;
			sDDSFreq = sFreqDDS*2.0/SampleRate;
			dDDSFreq = 0.0;
			SignalDds = (sFreqDDS + dFreqDDS);
		}
		else if(tmpFreq > (BPF2_END - SampleRate))
		{
			int delta = (BPF2_END - SampleRate) - tmpFreq;
			sFreqFilter1 -= delta;
			dFreqFilter1 = 0;
			if(sFreqFilter1 > SampleRate/2)
				sFreqFilter1 = SampleRate/2;
			else if(sFreqFilter1 < -SampleRate/2)
				sFreqFilter1 = -SampleRate/2;
			sFilter = sFreqFilter1*2.0/SampleRate;
			dFilter = 0.0;
			SignalFilter = sFreqFilter1;
			sFreqDDS = -(BPF2_END - SampleRate);
			dFreqDDS = 0;
			sDDSFreq = sFreqDDS*2.0/SampleRate;
			dDDSFreq = 0.0;
			SignalDds = (sFreqDDS + dFreqDDS);
		}
		else
		{
			sFreqDDS = -tmpFreq;
			dFreqDDS = 0;
			sDDSFreq = sFreqDDS*2.0/SampleRate;
			dDDSFreq = 0.0;
			SignalDds = (sFreqDDS + dFreqDDS);
		}

	}
	else if(bandNum == BAND07M && TRxMode == RX)
	{
		if(tmpFreq < BPF07_START)
		{
			int delta = BPF07_START - tmpFreq;
			sFreqFilter1 -= delta;
			dFreqFilter1 = 0;
			if(sFreqFilter1 > SampleRate/2)
				sFreqFilter1 = SampleRate/2;
			else if(sFreqFilter1 < -SampleRate/2)
				sFreqFilter1 = -SampleRate/2;
			sFilter = sFreqFilter1*2.0/SampleRate;
			dFilter = 0.0;
			SignalFilter = sFreqFilter1;
			sFreqDDS = -BPF07_START;
			dFreqDDS = 0;
			sDDSFreq = sFreqDDS*2.0/SampleRate;
			dDDSFreq = 0.0;
			SignalDds = (sFreqDDS + dFreqDDS);
		}
		else if(tmpFreq > (BPF07_END - SampleRate))
		{
			int delta = (BPF07_END - SampleRate) - tmpFreq;
			sFreqFilter1 -= delta;
			dFreqFilter1 = 0;
			if(sFreqFilter1 > SampleRate/2)
				sFreqFilter1 = SampleRate/2;
			else if(sFreqFilter1 < -SampleRate/2)
				sFreqFilter1 = -SampleRate/2;
			sFilter = sFreqFilter1*2.0/SampleRate;
			dFilter = 0.0;
			SignalFilter = sFreqFilter1;
			sFreqDDS = -(BPF07_END - SampleRate);
			dFreqDDS = 0;
			sDDSFreq = sFreqDDS*2.0/SampleRate;
			dDDSFreq = 0.0;
			SignalDds = (sFreqDDS + dFreqDDS);
		}
		else
		{
			sFreqDDS = -tmpFreq;
			dFreqDDS = 0;
			sDDSFreq = sFreqDDS*2.0/SampleRate;
			dDDSFreq = 0.0;
			SignalDds = (sFreqDDS + dFreqDDS);
		}
	}
	else
	{
		sFreqDDS = clampDdsHz(-Freq + SampleRate/2);	// centre 0 .. 35 MHz
		dFreqDDS = 0;
		sDDSFreq = sFreqDDS*2.0/SampleRate;
		dDDSFreq = 0.0;
		SignalDds = (sFreqDDS + dFreqDDS);
	}
	updateDbmState();
}

int Panarama::GetDDSFreq()
{
	return -(sFreqDDS+dFreqDDS) + SampleRate/2;
}

void Panarama::SetLockScreen(bool state)
{
	LockScreen = state;
	IsMoveGrid = false;
	StepMoveGrid = 0;
}
void Panarama::SetLockBandFilter(bool state)
{
	LockBand = state;
	IsMoveGrid = false;
	StepMoveGrid = 0;
}

void Panarama::SetLockFilter(bool state)
{
	LockFilter = state;
	IsMoveGrid = false;
	StepMoveGrid = 0;
}

void Panarama::SetSampleRate(int Freq)
{
	int BandPassHigh = (sBandPassHigh + dBandPassHigh)*SampleRate/2.0;
	int BandPassLow = (sBandPassLow + dBandPassLow)*SampleRate/2.0;
	int Pich = sPich*SampleRate/2.0;

	SampleRate = Freq;

	sDDSFreq = sFreqDDS*2.0/SampleRate;
	dDDSFreq = 0.0;
	sFilter = sFreqFilter1*2.0/SampleRate;
	dFilter = 0.0;

	sPich = Pich*2.0/SampleRate;

	sBandPassLow = BandPassLow*2.0/SampleRate;
	dBandPassLow =  0.0;
	sBandPassHigh = BandPassHigh*2.0/SampleRate;
	dBandPassHigh = 0.0;

	LimitMinLowBand = -20000*2.0/SampleRate;
	LimitMaxHighBand = 20000*2.0/SampleRate;

	SetStepGrid();
	BeginX = -1.0/(sScaleRuleX + dScaleRuleX) - (sPosZoomPan + dPosZoomPan)*(1.0/(sScaleRuleX + dScaleRuleX)) + (sPosZoomPan + dPosZoomPan);
	EndX   = 1.0/(sScaleRuleX + dScaleRuleX) - (sPosZoomPan + dPosZoomPan)*(1.0/(sScaleRuleX + dScaleRuleX)) + (sPosZoomPan + dPosZoomPan);

	Len = BeginX + 1;
	StepCount = ((int)(Len/Step));

	sRit = sRitValue*2.0f/SampleRate;
	dRit = 0.0f;
	isUpdate = true;
}

// the device shows at most spanHz (SDR-Micron: 48 kHz; <= 0: the whole band scope): no zoom wider
void Panarama::setDeviceSpanMax(double spanHz)
{
	devZoomMin = (spanHz > 0 && SampleRate > spanHz) ? qBound(1.0, SampleRate / spanHz, ZOOM_MAX) : 1.0;
	if(sScaleRuleX + dScaleRuleX < devZoomMin)
		setViewState(devZoomMin, 0.0);
	isUpdate = true;
}

int Panarama::GetSampleRate()
{
	return SampleRate;
}

void Panarama::GetBandFilter(double &Low, double &High)
{
	if(rxFocus == 1)
	{
		GetBandFilter2(Low, High);
		return;
	}
	High = (sBandPassHigh + dBandPassHigh)*SampleRate/2.0;
	Low = (sBandPassLow + dBandPassLow)*SampleRate/2.0;
}

void Panarama::SetVisibleInfo(int state)
{
	IsVisibleInfo = (bool)state;
	isUpdate = true;
}

void Panarama::SetBandFilter(int Low, int High)
{
	if(rxFocus == 1)
	{
		SetBandFilter2(Low, High);		// the second receiver is the active one
		return;
	}
	if(BandLow != Low)
	{
		BandLow = Low;
		sBandPassLow = BandLow*2.0/SampleRate;
		dBandPassLow = 0.0;
		SignalBandLow = (sBandPassLow + dBandPassLow);
		isUpdate = true;

	}
	if(BandHigh != High)
	{
		BandHigh = High;
		sBandPassHigh = BandHigh*2.0/SampleRate;
		dBandPassHigh = 0.0;
		SignalBandHigh = (sBandPassHigh + dBandPassHigh);
		isUpdate = true;
	}
	isUpdate = true;
}

void Panarama::SetTxBandFilter(int Low, int High)
{
	BandTxLow = Low;
	BandTxHigh = High;

	isUpdate = true;
}

void Panarama::SetLowBand(int Freq)
{
	if(BandLow != Freq)
	{
		sBandPassLow = Freq*2.0/SampleRate;
		dBandPassLow = 0.0;

		SignalBandLow = (sBandPassLow + dBandPassLow);
	}
	isUpdate = true;
}

void Panarama::SetHighBand(int freq)
{
	if(BandHigh != freq)
	{
		sBandPassHigh = freq*2.0/SampleRate;
		dBandPassHigh = 0.0;

		SignalBandHigh = (sBandPassHigh + dBandPassHigh);
	}
	isUpdate = true;
}

void Panarama::SetFilter(int Freq)
{
	if((sFreqFilter1+dFreqFilter1) == Freq)
		return;

	sFreqFilter1 = Freq;
	dFreqFilter1 = 0;

	// the receiver is independent of the band scope: its offset from the panorama centre is not
	// limited to the panorama span (was +-SampleRate/2), only the receiver frequency itself is
	// (-35 .. 35 MHz, below 0 mirrored)
	{
		int centre = SampleRate/2 - (sFreqDDS + dFreqDDS);
		int rx = qBound(-PAN_FREQ_MAX, centre + sFreqFilter1, PAN_FREQ_MAX);
		sFreqFilter1 = rx - centre;
	}

	sFilter = sFreqFilter1*2.0/SampleRate;
	dFilter = 0.0;
	isUpdate = true;
}

int Panarama::GetFilter()
{
	return (sFreqFilter1 + dFreqFilter1);
}

void Panarama::SetPitch(int Freq)
{
	if(rxFocus == 1)
	{
		// the second receiver keeps its VFO B frequency: the filter moves with the pitch
		double f2 = (sFilter2 + dFilter2)*SampleRate/2.0 + pitchVal2;
		sPich2 = Freq*2.0/SampleRate;
		dPich2 = 0.0;
		pitchVal2 = Freq;
		sFilter2 = f2*2.0/SampleRate - sPich2;
		dFilter2 = 0.0;
		isUpdate = true;
		return;
	}
	sPich = Freq*2.0/SampleRate;
	dPich = 0.0;
	pitchVal = Freq;
}

int Panarama::GetPitch()
{
	return pitchVal;
}

int Panarama::GetPitch2()
{
	return pitchVal2;
}

void Panarama::setRxFocus(int r)
{
	rxFocus = r;
	isUpdate = true;
}

void Panarama::SetSpectrRate(int Val)
{
	meanSetting = Val;
	updateMeanBuff();
}

void Panarama::setSpectrumFramePeriod(int ms)
{
	spectrumFramePeriod = ms;
	updateMeanBuff();
	updateWaterfallRate();
}

void Panarama::setAveragingStep(int stepMs, int preAvgMs)
{
	if(stepMs == avgStepMs && preAvgMs == avgPreMs)
		return;
	avgStepMs = stepMs;
	avgPreMs = preAvgMs;
	updateMeanBuff();
}

double Panarama::averagingTau() const
{
	// SR 2..31: linear, (SR - 1) steps of avgStepMs; a boxcar of T ms (the averaging the frames
	// already have) smooths about as an exponential of T / 2: taken off
	return qMax(0.005, (meanSetting - 1) * avgStepMs / 1000.0 - avgPreMs / 2000.0);
}

QString Panarama::spectrumRateText() const
{
	if(meanSetting <= 1 || spectrumFramePeriod <= 0)
		return QString("off");
	double tau = (meanSetting - 1) * avgStepMs / 1000.0;
	if(tau < 1.0)
		return QString("%1 ms").arg(qRound(tau * 1000));
	return QString("%1 s").arg(tau, 0, 'f', 2);
}

QString Panarama::waterfallRateText() const
{
	if(spectrumFramePeriod <= 0)
		return QString("1/%1").arg(LineSpeedMax, 0, 'f', 1);
	// the mean rate (the carry makes it exact), at most one line per frame
	double linesPerSec = 1000.0 / spectrumFramePeriod;
	if(wfLinePeriodMs > 0)
		linesPerSec = qMin(linesPerSec, 1000.0 / wfLinePeriodMs);
	if(linesPerSec < 1.0)
		return QString("%1 s/l").arg(1.0/linesPerSec, 0, 'f', 1);
	return QString("%1 l/s").arg(linesPerSec, 0, 'f', 1);
}

// Averaging time = slider value x panorama timer period (as before, when one spectrum
// came per timer tick); with slower spectrum frames fewer of them are averaged.
void Panarama::updateMeanBuff()
{
	int n = meanSetting;
	if(spectrumFramePeriod > 0)
		n = qRound((double)meanSetting * fps / spectrumFramePeriod);
	if(n > NUM_MEANE_BUFF-1)
		n = NUM_MEANE_BUFF-1;
	if(n < 1)
		n = 1;
	MeanBuff = n;
	if(CircleCnt >= MeanBuff)
		CircleCnt = 0;

	// SR slider (1..31) for device frames: 1 = no smoothing, 2..31 = time constant in linear
	// steps (setAveragingStep: 20 ms, up to 600 ms), the
	// same at every speed: alpha = 1 - exp(-T/tau), T = the measured frame period. All frames
	// are used, so at Normal / Fast the noise is smoother at the same response time.
	if(meanSetting <= 1 || spectrumFramePeriod <= 0)
		iirAlpha = 1.0f;
	else
	{
		double tau = averagingTau();
		iirAlpha = (float)(1.0 - exp(-smChainCount() * spectrumFramePeriod / 1000.0 / tau));
	}
}

void Panarama::SetWaterfallRate(int Val)
{
	wrSetting = Val;
	updateWaterfallRate();
	isUpdate = true;
}

void Panarama::updateWaterfallRate()
{
	if(spectrumFramePeriod > 0)
	{
		// Device frames: WR (1..99, the front panel) sets the waterfall speed, linear in lines
		// per second as the AetherSDR law (core/WaterfallRate.h, localRowsPerSec): WR 1 = the
		// AetherSDR minimum, 0.2 lines/s (one line per 5 s); WR 99 = the fastest - a line per
		// frame (the FFT rate, Panorama options -> Waterfall); linear between them.
		// A line is the power mean of the frames of its time; the new waterfall glides between
		// the lines (WfRhi)
		LineSpeedMax = 1.0;
		const int wr = qBound(1, wrSetting, 99);
		const double frameRate = 1000.0/qMax(1, spectrumFramePeriod);	// lines per second
		const double slowest = qMin(0.2, frameRate);
		int ms = 0;										// 0: every frame is a line
		if(wr < 99)
		{
			const double rowsPerSec = slowest + (wr - 1)/98.0*(frameRate - slowest);
			ms = (rowsPerSec < frameRate - 1e-6) ? qMax(1, qRound(1000.0/rowsPerSec)) : 0;
		}
		if(ms != wfLinePeriodMs)
			setWaterfallLinePeriod(ms);
	}
	else
	{
		double val = wrSetting/10.0;
		LineSpeedMax = qBound(1.0, val, 10.0);
	}
	if(CntLineSpeed >= LineSpeedMax)
		CntLineSpeed = 0;
}

void Panarama::Start()
{
	TimerTxToRx.start(500);
	TimerPeriodGetMax.start(500);
	IsPeriodGetMax = true;
	IsStart = true;
	isUpdate = true;
	IsMoveUpdate = true;
}
// v390 / v391: the radio was switched on: the automatic levels start at the least sensitivity -
// the waterfall black (its black level above every signal) and the panorama trace under the
// bottom of its scale - and come down to their targets: the waterfall goes from black to normal,
// the panorama trace rises from the bottom (before, the frames of the start's ADC overload lit
// the waterfall and threw the trace about). v393: from 25 dB above the noise of the last use
// (a short way down); without one from 0 dB, above any signal of the device
void Panarama::startLevelsDark()
{
	const float START_ABOVE_NOISE_DB = 25.0f;
	const float START_DB = lastNoiseValid ? qMin(0.0f, lastNoiseDb + START_ABOVE_NOISE_DB) : 0.0f;
	qDebug().noquote() << QString("Panarama: the levels start at %1 dB (the noise of the last use: %2)")
		.arg(START_DB, 0, 'f', 1).arg(lastNoiseValid ? QString::number(lastNoiseDb, 'f', 1) : QString("none"));
	startHold = true;
	startFill = false;
	startHoldTimer.start();
	wfNoiseVis = START_DB;			// the waterfall black level: above everything - black
	wfNoiseVisValid = true;
	LowDb = (int)START_DB;
	CntBegin = 0;
	if(pPanOpt->ui.cbAutoLevel->currentIndex() != MULTIHAND)
	{
		// the bottom of the panorama scale (automatic in Auto and Semi-auto): above everything,
		// the trace under it; the automatics bring it down (up to 2 dB a step of 25 ms)
		sOffsetDbm = START_DB;
		dOffsetDbm = 0.0;
		SaveOffsetDbm = sOffsetDbm + dOffsetDbm;
		SaveLenDbmY = sLenDbmY + dLenDbmY;
		SetStepDbm();
	}
	isUpdate = true;
}

void Panarama::Stop()
{
	if(pPanOpt->ui.chbStopWhenTx->isChecked())
	{
		minDbm = LowDb + pPanOpt->ui.sbWfMinOffset->value() - pPanOpt->ui.sbSpMinOffset->value();
		maxDbm = HighDb - LowDb + pPanOpt->ui.sbWfMaxOffset->value() - pPanOpt->ui.sbSpMaxOffset->value();
	}
	else
	{
		minDbm = LowDb + pPanOpt->ui.sbWfMinOffset->value() - pPanOpt->ui.sbSpMinOffset->value();
		maxDbm = HighDb - LowDb + pPanOpt->ui.sbWfMaxOffset->value() - pPanOpt->ui.sbSpMaxOffset->value();
	}
	TimerAutosetDbm.stop();
	IsMoveUpdate = false;
	TimerTxToRx.stop();
	IsMoveGrid = false;
	IsStart = false;
	StepMoveGrid = 0;

	updateDbmState();
}

void Panarama::SetLockGrid(bool state)
{
	LockGrid = state;
}
void Panarama::SlotChangedSettings()
{
	isUpdate = true;
	sOffsetDbm = pPanOpt->PanOption.OffsetDbm;
	dOffsetDbm = 0;
	sLenDbmY = pPanOpt->PanOption.LenDbm;
	dLenDbmY = 0;

	sPosZoomPan = pPanOpt->PanOption.ZoomPos;
	dPosZoomPan = 0.0;

	if(sLenDbmY < 5)
	{
		sLenDbmY = 5;
		pPanOpt->PanOption.LenDbm = 5;
	}
	SaveOffsetDbm = sOffsetDbm + dOffsetDbm;
	SaveLenDbmY = sLenDbmY + dLenDbmY;
	PosYNum = oy2_5/(1.0-posRule)*SaveLenDbmY;
	for(int j = 0; j < NUM_MEANE_BUFF; j++)
	{
		MeanMin[j] = SaveOffsetDbm;
		MeanMax[j] = SaveLenDbmY;
	}

	Cursor = (CURSOR)pPanOpt->PanOption.TypeCursor;
	sRuleYPos = (double)pPanOpt->PanOption.RulePosY;
	TRxMode = RX;
	sScaleRuleX = pPanOpt->getZoom();
	if(sScaleRuleX < 1.0 || sScaleRuleX > ZOOM_MAX)
		sScaleRuleX = 1.0;
	dScaleRuleX = 0.0;

	PosYNum = oy2_5/(1.0-posRule)*SaveLenDbmY;

	SetStepDbm();
	OffsetNum = (1.1*ox10)/(sScaleRuleX + dScaleRuleX);
	emit ChangeZoom(sScaleRuleX + dScaleRuleX);
	SetPowerComp(pPanOpt->ui.cbPowerChange->currentIndex());
}

void Panarama::SlotChangeFilter()
{
	IsChangedFilter = false;
	TimerChangedFilter.stop();
	isUpdate = true;
}

void Panarama::SetCalibrateK(float Val)
{
	CalibrateLevel = Val;
}

void Panarama::SetTRxMode(TRXMODE Mode)
{
	if(Mode == TX && TRxMode == RX)
		rxLevelsSave();				// any transmission: the receiving levels are kept
	else if(Mode == RX && TRxMode == TX)
		rxLevelsRestore();			// and put back at once
	TrxCnt = 0;
	IsMoveUpdate = !(bool)Mode;
	TRxMode = Mode;
	pPanOpt->PanOption.TRxMode = TRxMode;
	if(TRxMode == RX)
		Start();
	else
	{
		MemTmp = IndxSubTexture;
		if(pPanOpt->ui.chbStopWhenTx->isChecked())
		{
			IsStart = false;
			IsMoveUpdate = false;
			TimerAutosetDbm.stop();		// else the automatic levels go on (DUP on, autoLevelsInTx)
		}
		TimerTxToRx.stop();
		IsMoveGrid = false;
		StepMoveGrid = 0;
		updateDbmState();
	}
	updateDbmState();
}

TRXMODE Panarama::GetTrxMode()
{
	return TRxMode;
}

void Panarama::SetSetupFilterMaxLevel()
{
	int nMax = 0;
	float tmp = pBuff[0];
	for(int i = 1; i < BUFF_SIZE; i++)
	{
		if(tmp < pBuff[i])
		{
			nMax = i;
			tmp = pBuff[i];
		}
	}
	nMax -= 2048;
	SetFilter((nMax/2048.0)*SampleRate/2.0);
	emit ChangeFilterFreq((nMax/2048.0)*SampleRate/2.0);
}

void Panarama::SlotPeriodGetMax()
{
	IsPeriodGetMax = false;
	TimerPeriodGetMax.stop();
}

float Panarama::GetfreqForMaxLevel()
{
	int nMax = 0;
	float tmp = pBuff[0];
	for(int i = 1; i < BUFF_SIZE; i++)
	{
		if(tmp < pBuff[i])
		{
			nMax = i;
			tmp = pBuff[i];
		}
	}
	nMax -= 2048;
	return (float)((nMax/2048.0)*SampleRate/2.0) + (-(sDDSFreq + dDDSFreq)*SampleRate*0.5 + SampleRate*0.5);
}

void Panarama::SpectrumEnable(bool State)
{
	IsEnableSp = State;
	isUpdate = true;
}

void Panarama::SlotTxToRx()
{
	isUpdate = true;
	if(TRxMode == TX)
		return;

	TimerTxToRx.stop();
	IsMoveUpdate = true;
	IsStart = true;
	if((spectrumFramePeriod > 0 || pPanOpt->ui.cbAutoLevel->currentIndex() != MULTIHAND) && IsMoveUpdate)
		TimerAutosetDbm.start(PAN_UPDATE);
}

void Panarama::SlotMousePos()
{
	posPress.setX(posMove.x());
	isUpdate = true;
}

void Panarama::SetScaleGrid(float Value)
{
	if(zoomLocked)
		return;
	sScaleRuleX = Value;
	dScaleRuleX = 0.0;

	if(sScaleRuleX < devZoomMin)
		sScaleRuleX = devZoomMin;
	else if(sScaleRuleX > ZOOM_MAX)
		sScaleRuleX = ZOOM_MAX;
	if(txFix)
	{
		// TX spectrum: not wider than its span, the filter in the centre
		if(sScaleRuleX < txZoomMin)
			sScaleRuleX = txZoomMin;
		sPosZoomPan = 0.0;
		dPosZoomPan = 0.0;
		emit ChangeZoomPos(0.0);
	}

	OffsetNum = (1.1*ox10)/(sScaleRuleX + dScaleRuleX);
	SetStepGrid();
	isUpdate = true;
}

// Zoom and its pivot set back (band button memory): the same window on the screen
void Panarama::setViewState(double zoom, double pos)
{
	sScaleRuleX = qBound(devZoomMin, zoom, ZOOM_MAX);
	dScaleRuleX = 0.0;
	sPosZoomPan = qBound(-1.0, pos, 1.0);
	dPosZoomPan = 0.0;
	OffsetNum = (1.1*ox10)/sScaleRuleX;
	emit ChangeZoom(sScaleRuleX);
	emit ChangeZoomPos(sPosZoomPan);
	SetStepGrid();
	isUpdate = true;
}

// v372: AetherSDR MicronSDR branch build 966 (stepMicronViewWidth): the series 24, 48, 96 ... kHz
// within the zoom's limits; the 1 % margin keeps a width already on the series from being chosen
// again. Narrower: the receiver to the centre (AetherSDR #1932); wider: the screen's centre stays.
bool Panarama::stepViewWidth(int dir)
{
	if(zoomLocked || txFix || dScaleRuleX != 0.0 || dPosZoomPan != 0.0 || SampleRate <= 0)
		return false;
	const double z = sScaleRuleX;
	const double curKhz = SampleRate/z/1000.0;
	const double minKhz = SampleRate/ZOOM_MAX/1000.0 - 0.5;
	const double maxKhz = SampleRate/qMax(1.0, devZoomMin)/1000.0 + 0.5;
	double target = 0.0;
	for(double w = 24.0; w <= maxKhz; w *= 2.0)
	{
		if(w < minKhz)
			continue;
		if(dir > 0)
		{
			if(w > curKhz*1.01)
			{
				target = w;
				break;
			}
		}
		else if(w < curKhz*0.99)
			target = w;					// the largest below the current width
	}
	if(!(target > 0.0))
		return false;
	const double zNew = qBound(qMax(1.0, devZoomMin), SampleRate/(target*1000.0), ZOOM_MAX);
	// the data x to be at the screen's centre: s = z*x + p*(1 - z) = 0
	const double xc = dir < 0 ? GetFilter()*2.0/SampleRate : sPosZoomPan*(1.0 - 1.0/z);
	const double pNew = fabs(1.0 - 1.0/zNew) < 1e-9 ? 0.0 : qBound(-1.0, xc/(1.0 - 1.0/zNew), 1.0);
	setViewState(zNew, pNew);
	return true;
}

float Panarama::GetScaleGrid()
{
	return (sScaleRuleX + dScaleRuleX);
}

void Panarama::Filter2On(bool state)
{
	IsFilter2 = state;
	IsCrossF1 = true;
	if(IsFilter2)
		emit ChangeFilterFreq2((sFilter2 + dFilter2)*SampleRate/2.0 + pitchVal2);
	isUpdate = true;
}

bool Panarama::IsFilter2On()
{
	return IsFilter2;
}

void Panarama::SetFilter2(int Freq)
{
	sFilter2 = Freq*2.0/SampleRate - sPich2;
	dFilter2 = 0.0;

	if(sFilter2 <= -1.0)
	{
		emit IsOnFilter2(false);
	}
	if(sFilter2 >= 1.0)
	{
		emit IsOnFilter2(false);
	}
	if(SignalFilter2 != (sFilter2 + dFilter2))
		emit ChangeFilterFreq2(Freq);
	SignalFilter2 = (sFilter2 + dFilter2);
	isUpdate = true;
}

int Panarama::GetFilter2()
{
	return (sFilter2 + dFilter2)*SampleRate/2;
}

void Panarama::GetBandFilter2(double &Low, double &High)
{
	High = (sBandPassHigh2 + dBandPassHigh2)*SampleRate/2.0;
	Low = (sBandPassLow2 + dBandPassLow2)*SampleRate/2.0;
}

void Panarama::SetBandFilter2(int Low, int High)
{
	if(BandLow2 != Low)
	{
		sBandPassLow2 = Low*2.0/SampleRate;
		dBandPassLow2 = 0.0;
		SignalBandLow2 = (sBandPassLow2 + dBandPassLow2);
		BandLow2 = Low;
	}
	if(BandHigh2 != High)
	{
		sBandPassHigh2 = High*2.0/SampleRate;
		dBandPassHigh2 = 0.0;
		SignalBandHigh2 = (sBandPassHigh2 + dBandPassHigh2);
		BandHigh2 = High;
	}
	isUpdate = true;
}

void Panarama::SetTxVfo(int val)
{
	if(val > 1)
		TxVfo = 1;
	else if(val < 1)
		TxVfo = 0;
	else
		TxVfo = val;
	isUpdate = true;
}

bool Panarama::IsFilter2OnPanoram()
{
	if((TxVfo != 0) && ((sFilter2+dFilter2) < 1.0 && (sFilter2+dFilter2) > -1.0))
		return true;
	else
		return false;
}

// ---- tuning on the Step grid (main window Step button): every receiver frequency set with the
// mouse (click, drag, wheel) is rounded to the nearest multiple of the step.
// Receiver frequency = DDS centre + filter offset; DDS centre = -freqDDS + SampleRate/2.
// Mouse wheel step: the Step times x4, x2, x1, 1/2, 1/4 (the Spectrum page), at least 1 Hz
int Panarama::wheelStepHz() const
{
	static const double k[5] = { 4.0, 2.0, 1.0, 0.5, 0.25 };
	int i = pPanOpt->cbWheelSpeed ? qBound(0, pPanOpt->cbWheelSpeed->currentIndex(), 4) : 2;
	return qMax(1, qRound(tuneStepHz()*k[i]));
}

int Panarama::tuneStepHz() const
{
	return StepDDSHz[qBound(0, numStepGridDDS, 18)];
}

int Panarama::roundToStep(int hz, int step)
{
	if(step <= 1)
		return hz;
	return (int)(floor((double)hz / step + 0.5) * step);
}

// filter offset that puts the receiver on the grid (the DDS centre as it is now),
// the receiver within 0 .. 35 MHz
int Panarama::snapFilterHz(int filterHz, int step) const
{
	int dds = -(sFreqDDS + dFreqDDS) + SampleRate/2;
	int rx = dds + filterHz;
	if(step <= 0)
		step = tuneStepHz();
	int snapped = roundToStep(rx, step);
	int rxMax = (PAN_FREQ_MAX / step) * step;
	snapped = qBound(-rxMax, snapped, rxMax);
	return filterHz + (snapped - rx);
}

// freqDDS that puts the receiver on the grid (the filter offset as it is now)
int Panarama::snapDdsHz(int freqDDS) const
{
	int rx = -freqDDS + SampleRate/2 + sFreqFilter1 + dFreqFilter1;
	return clampDdsHz(freqDDS - (roundToStep(rx, tuneStepHz()) - rx));
}

// freqDDS with the panorama centre (= -freqDDS + SampleRate/2) within 0 .. 35 MHz
int Panarama::clampDdsHz(int freqDDS) const
{
	int centre = qBound(-PAN_FREQ_MAX, SampleRate/2 - freqDDS, PAN_FREQ_MAX);
	return SampleRate/2 - centre;
}

bool Panarama::leftHanded() const
{
	return pPanOpt->ui.chbSwapLeftRight->isChecked();
}

// Tuning speed, Hz per pixel of the pointer movement, from the height of the pointer in the
// panorama: bottom (the frequency scale) 0 % .. top 100 %, exponential 10 .. 500 Hz; below
// the panorama (waterfall) = the slowest
double Panarama::panTuneHzPerPx(double y) const
{
	double t = (1.0 - posRule) > 1e-6 ? (y - posRule)/(1.0 - posRule) : 0.0;
	t = qBound(0.0, t, 1.0);
	return PAN_TUNE_HZPX_MIN * pow((double)PAN_TUNE_HZPX_MAX/PAN_TUNE_HZPX_MIN, t);
}

// Receiver and filter to the frequency under screen x, on the 10 Hz grid (the press of the
// tuning button; the drag after it is relative, see mouseMoveEvent)
// The second receiver (VFO B offset from the centre, Hz). Its filter is drawn at the offset
// minus its CW tone, so the tone line is at the VFO B frequency.
int Panarama::filter2Hz() const
{
	return qRound((sFilter2 + dFilter2)*SampleRate/2.0 + pitchVal2);
}

void Panarama::setFilter2Hz(int hz)
{
	sFilter2 = hz*2.0/SampleRate - sPich2;
	dFilter2 = 0.0;
	isUpdate = true;
}

// Click on the spectrum with the second receiver active: VFO B (its CW tone line) under x
void Panarama::panTune2ToX(double x)
{
	double f = (x - sPosZoomPan - dPosZoomPan)/(sScaleRuleX + dScaleRuleX) + (sPosZoomPan + dPosZoomPan);
	setFilter2Hz(snapFilterHz(qRound(f*SampleRate/2.0), PAN_TUNE_GRID_HZ));
}

void Panarama::panTuneToX(double x)
{
	double f = (x - sPosZoomPan - dPosZoomPan)/(sScaleRuleX + dScaleRuleX) + (sPosZoomPan + dPosZoomPan) - (sPich + dPich);
	int hz = snapFilterHz(qRound(f*SampleRate/2.0), PAN_TUNE_GRID_HZ);	// receiver 0 .. 35 MHz
	sFreqFilter1 = hz;
	dFreqFilter1 = 0;
	sFilter = hz*2.0/SampleRate;
	dFilter = 0.0;
}

// Short left click on the frequency scale: the receiver frequency stays, the panorama
// (BS0 centre) is retuned so that the receiver lands under screen x - the filter is drawn
// at the click (the same point a tuning click there would give). Centre within the panorama
// range; if it hits the limit the filter stops short of the click.
void Panarama::ruleClickToX(double x)
{
	double p = sPosZoomPan + dPosZoomPan;
	if(rx2Active())
	{
		// the second receiver is the active one: it lands under x (its CW tone line at x)
		double f2 = (x - p)/(sScaleRuleX + dScaleRuleX) + p;
		retuneKeepRx(sFreqDDS + dFreqDDS + qRound(f2*SampleRate/2.0) - filter2Hz());
		return;
	}
	double f = (x - p)/(sScaleRuleX + dScaleRuleX) + p - (sPich + dPich);
	int off = qRound(f*SampleRate/2.0);				// wanted filter offset from the centre
	retuneKeepRx(sFreqDDS + dFreqDDS + off - (sFreqFilter1 + dFreqFilter1));
}

// New panorama centre (as freqDDS, clamped to the range); the receiver, the filter and the
// second filter keep their frequencies (receiver = centre + filter offset)
void Panarama::retuneKeepRx(int freqDDS)
{
	int dds0 = sFreqDDS + dFreqDDS;
	int filt0 = sFreqFilter1 + dFreqFilter1;
	int dds = clampDdsHz(freqDDS);
	int filt = filt0 + (dds - dds0);
	sFreqDDS = dds;
	dFreqDDS = 0;
	sDDSFreq = dds*2.0/SampleRate;
	dDDSFreq = 0.0;
	sFreqFilter1 = filt;
	dFreqFilter1 = 0;
	sFilter = filt*2.0/SampleRate;
	dFilter = 0.0;
	sFilter2 += dFilter2 + (dds - dds0)*2.0/SampleRate;
	dFilter2 = 0.0;
}

// Triangle released after a drag: it goes back to the centre of the screen and the panorama
// is retuned so that the picture stays (the frequency at the screen centre becomes the
// panorama centre); the receiver keeps its frequency. Screen x of data d: z*d + p*(1 - z).
void Panarama::zoomerRecentre()
{
	double z = sScaleRuleX + dScaleRuleX;
	double p = sPosZoomPan + dPosZoomPan;
	double d0 = p*(z - 1.0)/z;						// data at the screen centre
	retuneKeepRx(sFreqDDS + dFreqDDS - qRound(d0*SampleRate/2.0));
	sPosZoomPan = 0.0;
	dPosZoomPan = 0.0;
	emit ChangeZoomPos(0.0);
	isUpdate = true;
}

// Short click on the triangle: the triangle to the centre and the receiver (filter) to the
// centre of the screen; the receiver frequency does not change, the panorama is retuned
// Transmission with DUP off: the panorama shows the own TX spectrum (48 kHz) - the window goes to
// the TX frequency with the given span; the view before is kept and set back by txViewOff.
// The receivers keep their frequencies (retuneKeepRx).
void Panarama::txViewOn(double centerHz, double spanHz)
{
	if(!txViewSaved)
	{
		txSaveDds = sFreqDDS + dFreqDDS;
		txSaveZoom = sScaleRuleX + dScaleRuleX;
		txSavePos = sPosZoomPan + dPosZoomPan;
		txSaveOffDb = sOffsetDbm + dOffsetDbm;
		txSaveLenDb = sLenDbmY + dLenDbmY;
		txViewSaved = true;
	}
	panMouse = PAN_NONE;
	ruleClickPending = false;
	ActionObject = UNPRESSED;
	txFix = true;
	txDupFix = false;
	txZoomMin = qBound(1.0, SampleRate/spanHz, ZOOM_MAX);
	retuneKeepRx(qRound(SampleRate/2.0 - centerHz));
	setViewState(txZoomMin, 0.0);
	txFixLevels();
}

void Panarama::txViewOff()
{
	txFix = false;
	if(!txViewSaved)
		return;
	txViewSaved = false;
	retuneKeepRx(txSaveDds);
	setViewState(txSaveZoom, txSavePos);
	// the dB scale of before (the same values rxLevelsRestore put back)
	sOffsetDbm = txSaveOffDb;
	dOffsetDbm = 0.0;
	sLenDbmY = txSaveLenDb;
	dLenDbmY = 0.0;
	SaveOffsetDbm = sOffsetDbm;
	SaveLenDbmY = sLenDbmY;
	PosYNum = oy2_5/(1.0-posRule)*SaveLenDbmY;
	pPanOpt->PanOption.OffsetDbm = sOffsetDbm;
	pPanOpt->PanOption.LenDbm = sLenDbmY;
	SetStepDbm();
	isUpdate = true;
}

// Transmission: the mouse may only zoom (right button on the frequency scale) and, without the
// TX spectrum, drag the dB scale; nothing that changes a frequency
bool Panarama::autoLevelsInTx() const
{
	return TRxMode == TX && !txFix && !txDupFix && !pPanOpt->ui.chbStopWhenTx->isChecked();
}

bool Panarama::txMouseAllowed(Qt::MouseButtons b, int obj) const
{
	if(TRxMode != TX && !txFix)
		return true;
	if(obj == RULE && (b & (Qt::LeftButton | Qt::RightButton)))
		return true;			// the zoom and the scale height (a short click does not retune)
	if(!txFix && obj == DB_PANEL)		// DUP on: the scale as in receive
		return true;
	return false;
}

// TX spectrum on the screen: the scale labels +20 (top) .. -100 (bottom), grid every 10 dB,
// not changeable (label = internal value + dbLabelShift)
void Panarama::txFixLevels()
{
	if(!txFix)
		return;
	sOffsetDbm = -100.0 - dbLabelShift;
	dOffsetDbm = 0.0;
	sLenDbmY = 120.0;
	dLenDbmY = 0.0;
	SaveOffsetDbm = sOffsetDbm;
	SaveLenDbmY = sLenDbmY;
	PosYNum = oy2_5/(1.0-posRule)*SaveLenDbmY;
	stepDb = 10;
	StepDbm = 10;
	isUpdate = true;
}

// TX with the receiver band scope (DUP on, CW): the antenna is off, the noise floor drops to
// about DUP_TX_FLOOR_DB - it is put "Min lvl offset" dB above the bottom once, at the start of
// the transmission; the height of the scale stays that of the reception. The scale can then be
// moved and stretched with the mouse as in receive (not stored; the receive scale comes back
// at the end of the transmission); the automatics are off.
void Panarama::txDupLevelsOn()
{
	if(TRxMode != TX || txFix)
		return;
	TimerAutosetDbm.stop();
	txDupFix = true;
	{
		const double DUP_TX_FLOOR_DB = -130.0;
		double bottom = DUP_TX_FLOOR_DB - pPanOpt->ui.sbSpMinOffset->value();
		sOffsetDbm = bottom - dbLabelShift;
		dOffsetDbm = 0.0;
		if(rxSnap.valid)
			sLenDbmY = rxSnap.lenDb;
		dLenDbmY = 0.0;
		SaveOffsetDbm = sOffsetDbm;
		SaveLenDbmY = sLenDbmY;
		PosYNum = oy2_5/(1.0-posRule)*SaveLenDbmY;
		SetStepDbm();
		isUpdate = true;
	}
}

// Start of the program: the receiver in the middle of the screen (not the remembered view)
void Panarama::centerOnReceiver()
{
	zoomerClick();
}

void Panarama::zoomerClick()
{
	sPosZoomPan = 0.0;
	dPosZoomPan = 0.0;
	emit ChangeZoomPos(0.0);
	ruleClickToX(0.0);
	isUpdate = true;
}

// Panorama follows the pointer; the receiver, the filter and the second filter keep their
// absolute frequencies (their offsets from the centre change with it). The receiver is
// independent of the band scope: the filter may leave the screen and the panorama range.
void Panarama::panDragToX(double x)
{
	int delta = qRound((x - panPressX)/(sScaleRuleX + dScaleRuleX)*SampleRate/2.0);
	int dds = clampDdsHz(panBaseFreqDDS + delta);	// centre 0 .. 35 MHz
	int filt = panBaseFilterHz + (dds - panBaseFreqDDS);
	sFreqDDS = dds;
	dFreqDDS = 0;
	sDDSFreq = dds*2.0/SampleRate;
	dDDSFreq = 0.0;
	sFreqFilter1 = filt;
	dFreqFilter1 = 0;
	sFilter = filt*2.0/SampleRate;
	dFilter = 0.0;
	sFilter2 = panBaseFilter2 + (dds - panBaseFreqDDS)*2.0/SampleRate;
	dFilter2 = 0.0;
}

void Panarama::SetStepFilter(int index)
{
	numStepGridFilter = index;
}

void Panarama::SetStepDDS(int index)
{
	numStepGridDDS = index;
}

void Panarama::SetMode(SDRMODE mode)
{
	if(rxFocus == 1)
	{
		Mode2 = mode;
		isUpdate = true;
		return;
	}
	Mode = mode;
	updateDbmState();
}

void Panarama::MedianFilter(float *pIn, int size)
{
	static int k = 0;
	static float MedianData[7];
	//
	memcpy(MedianTimeBuff[k], pIn, size*sizeof(float));
	for(int i = 0; i < size; i++)
	{
		for(int j = 0; j < 7; j++)
			MedianData[j] = MedianTimeBuff[j][i];
		qsort(MedianData, 7, sizeof(float), pancompare);
		pIn[i] = MedianData[3];

	}
	if(++k > 6)
		k = 0;
}

void Panarama::GetPeak(int *freq, float *dbm)
{
	int nMax = 0;
	float tmp = pBuff[0];
	for(int i = BUFF_SIZE/2 + 20; i < BUFF_SIZE; i++)
	{
		if(tmp < pBuff[i])
		{
			nMax = i;
			tmp = pBuff[i];
		}
	}
	nMax -= 2048;
	nMax = (float)((nMax/2048.0f)*SampleRate/2.0f) + (-(sDDSFreq + dDDSFreq)*SampleRate*0.5f + SampleRate*0.5f);

	*freq = nMax;
	*dbm = tmp;
}

void Panarama::setRit(bool state)
{
	isRitOn = state;
	ritLimLow = sFreqFilter1 - RIT_LIMIT;
	if(ritLimLow < -SampleRate/2)
		ritLimLow = -SampleRate/2;
	ritLimHigh = sFreqFilter1 + RIT_LIMIT;
	if(ritLimHigh > SampleRate/2)
		ritLimHigh = SampleRate/2;
	glRitLimLow = ritLimLow *2.0f/SampleRate;
	glRitLimHigh= ritLimHigh*2.0f/SampleRate;
	isUpdate = true;
	emit ChangeRitValue(signalRitValue);
	emit ChangeFilterFreq(SignalFilter);
}

bool Panarama::isRit()
{
	return isRitOn;
}

void Panarama::setRitValue(int value)
{
	if(value == (sRitValue+dRitValue))
		return;

	if(value > RIT_LIMIT)
		ritValue = RIT_LIMIT;
	else if(value < -RIT_LIMIT)
		ritValue = -RIT_LIMIT;
	else
		ritValue = value;
	sRitValue = ritValue;
	dRitValue = 0;
	sRit = sRitValue*2.0f/SampleRate;
	dRit = 0.0f;
	isUpdate = true;
}

int Panarama::getRitValue()
{
	return sRitValue + dRitValue;
}

void Panarama::setXit(bool state)
{
	xitOn = state;
	isUpdate = true;
}

void Panarama::setXitValue(int value)
{
	xitHz = qBound(-RIT_LIMIT, value, RIT_LIMIT);
	isUpdate = true;
}

void Panarama::SlotChangedParametersFreq()
{
	if(SignalDds != (sFreqDDS + dFreqDDS))
	{
		emit ChangeCentrFreq(-sFreqDDS-dFreqDDS+ SampleRate/2);
		SignalDds = sFreqDDS + dFreqDDS;

		updateDbmState();
	}
	if(offsetDbm != (sOffsetDbm + dOffsetDbm))
	{
		offsetDbm = sOffsetDbm + dOffsetDbm;
		emit ChangedDbm(offsetDbm, scaleDbm);
	}
	else if(scaleDbm != (sLenDbmY + dLenDbmY))
	{
		scaleDbm = sLenDbmY + dLenDbmY;
		emit ChangedDbm(offsetDbm, scaleDbm);
	}
	if(SignalFilter != (sFreqFilter1 + dFreqFilter1))
	{
		emit ChangeFilterFreq(sFreqFilter1 + dFreqFilter1);
		SignalFilter = sFreqFilter1 + dFreqFilter1;

		updateDbmState();
	}
	if(SignalBandLow != (sBandPassLow + dBandPassLow))
	{
		emit ChangeFilterLowFreq((sBandPassLow + dBandPassLow)*SampleRate/2.0);
		SignalBandLow = (sBandPassLow + dBandPassLow);
		BandLow = (sBandPassLow + dBandPassLow)*SampleRate/2.0;
	}
	if(SignalBandHigh != (sBandPassHigh + dBandPassHigh))
	{
		emit ChangeFilterHighFreq((sBandPassHigh + dBandPassHigh)*SampleRate/2.0);
		SignalBandHigh = sBandPassHigh + dBandPassHigh;
		BandHigh = (sBandPassHigh + dBandPassHigh)*SampleRate/2.0;
	}
	if(SignalFilter2 != (sFilter2 + dFilter2))
	{
		if(IsFilter2)
		{
			emit ChangeFilterFreq2((sFilter2 + dFilter2)*SampleRate/2.0 + pitchVal2);
			SignalFilter2 = (sFilter2 + dFilter2);
		}
	}
	if(SignalBandLow2 != (sBandPassLow2 + dBandPassLow2))
	{
		emit ChangeFilterLowFreq2((sBandPassLow2 + dBandPassLow2)*SampleRate/2.0);
		SignalBandLow2 = (sBandPassLow2 + dBandPassLow2);
		BandLow2 = (sBandPassLow2 + dBandPassLow2)*SampleRate/2.0;
	}
	if(SignalBandHigh2 != (sBandPassHigh2 + dBandPassHigh2))
	{
		emit ChangeFilterHighFreq2((sBandPassHigh2 + dBandPassHigh2)*SampleRate/2.0);
		SignalBandHigh2 = sBandPassHigh2 + dBandPassHigh2;
		BandHigh2 = (sBandPassHigh2 + dBandPassHigh2)*SampleRate/2.0;
	}
	if(signalRitValue != (sRitValue + dRitValue))
	{
		emit ChangeRitValue(sRitValue + dRitValue);
		signalRitValue = sRitValue + dRitValue;
		emit ChangeFilterFreq(SignalFilter);
	}
}

void Panarama::SlotRitColor()
{
	if(isOutOfRit)
	{
		alphaRitLim = 1.0;
		isOutOfRit = false;
		isUpdate = true;
	}
	else if(alphaRitLim > 0.0)
	{
		alphaRitLim -= 0.01;
		isUpdate = true;
	}
}

// Band of the panorama (for its dB scale state per band). Device frames: by the panorama
// centre, not by the receiver - a click on the wide panorama outside the amateur band must not
// switch the dB scale and restart the auto level while the picture stays the same.
int Panarama::getBandNum()
{
	// band of the receiver frequency (not of the panorama centre)
	int F = -sFreqDDS - dFreqDDS + SampleRate/2 + sFreqFilter1 + dFreqFilter1;
	if(F >= BPF160_START && F <= BPF160_END)
		return (0);
	else if(F >= BPF80_START && F <= BPF80_END)
		return (1);
	else if(F >= BPF60_START && F <= BPF60_END)
		return (2);
	else if(F >= BPF40_START && F <= BPF40_END)
		return (3);
	else if(F >= BPF30_START && F <= BPF30_END)
		return (4);
	else if(F >= BPF20_START && F <= BPF20_END)
		return (5);
	else if(F >= BPF17_START && F <= BPF17_END)
		return (6);
	else if(F >= BPF15_START && F <= BPF15_END)
		return (7);
	else if(F >= BPF12_START && F <= BPF12_END)
		return (8);
	else if(F >= BPF10_START && F <= BPF10_END)
		return (9);
	else if(F >= BPF6_START && F <= BPF6_END)
		return (10);
	else if(F >= BPF2_START && F <= BPF2_END)
		return (11);
	else if(F >= BPF07_START && F <= BPF07_END)
		return (12);
	else
		return (13);
}

// The dB scale of the panorama is no longer kept per band or for TX (the level automatics and
// the common stored levels decide it); only the RX / TX state is followed
void Panarama::updateDbmState()
{
	TRxModeOld = TRxMode;
	isUpdate = true;
}

QString Panarama::freqToStr(double freq)
{
    bool addminus = freq < 0;
    if (addminus)
        freq *= -1;
    QString str = QString::number(qint64(freq));
    int pass = (str.length() - 1) / 3;
    if (pass > 3)
        pass = 3;
    int start_len = str.length();
    for(int i = 1; i <= pass; i++)
    {
       str.insert(start_len - i * 3, " ");
    }

    if (addminus)
        str = "-" + str;

    return str;
}

void Panarama::readSettings(QSettings *pSettings)
{
	float tmp = 0;
	pSettings->beginGroup("PanSettings");
		lvlTopDb = qBound(-200.0, pSettings->value("LevelTopDb", -30.0).toDouble(), 50.0);
		lvlBottomDb = qBound(-250.0, pSettings->value("LevelBottomDb", -120.0).toDouble(), 40.0);
		// the dB scale: one for everything (no longer per band / for TX)
		sOffsetDbm = qBound(-200.0f, pSettings->value("DbOffset", -140.0f).toFloat(), 50.0f);
		dOffsetDbm = 0.0;
		sLenDbmY = qBound(10.0f, pSettings->value("DbScale", 120.0f).toFloat(), 200.0f);
		dLenDbmY = 0.0;
		currentBand = getBandNum();
		(void)tmp;
		sPosRule = pSettings->value("posRule", 250).toInt();
		dPosRule = 0;

		if(sPosRule > (height()-RULE_HEIGH))
			posRule = 1.0 - (height() - RULE_HEIGH)*2.0/height();

		posRule = 1.0 - sPosRule*2.0/height();

		lenRule = RULE_HEIGH*2.0f/height();
		set3D(pSettings->value("Pan3D", false).toBool());
		// v393: the noise of the last use: where the levels of the start begin
		if(pSettings->contains("StartNoiseDb"))
		{
			lastNoiseDb = qBound(-250.0f, pSettings->value("StartNoiseDb").toFloat(), 0.0f);
			lastNoiseValid = true;
		}
	pSettings->endGroup();

	SetStepDbm();
}

void Panarama::writeSettings(QSettings *pSettings)
{
	qDebug() << "Panarama: writeSettings()";
	pSettings->beginGroup("PanSettings");
		pSettings->setValue("DbOffset", txFix ? txSaveOffDb : sOffsetDbm + dOffsetDbm);	// the dB scale (one for everything)
		pSettings->setValue("DbScale", txFix ? txSaveLenDb : sLenDbmY + dLenDbmY);
		pSettings->setValue("posRule", sPosRule);
		pSettings->setValue("LevelTopDb", lvlTopDb);		// Semi-auto, Manual: top of the scale
		pSettings->setValue("LevelBottomDb", lvlBottomDb);	// Manual: bottom of the scale
		pSettings->setValue("Pan3D", pan3dOn);				// 3D panorama
		if(lastNoiseValid)
			pSettings->setValue("StartNoiseDb", lastNoiseDb);	// v393: the start of the levels
	pSettings->endGroup();
}



// ---- the network spots (SpotNet), drawn as SDROxide draws them (spectrum_view.rs: the network
// spot markers) ---------------------------------------------------------------------------------------

void Panarama::setSpots(const QVector<SpotMark> &marks)
{
	spotMarks = marks;
	if(spotHover >= marks.size())
		spotHover = -1;
	isUpdate = true;
}

void Panarama::setSpotStyle(bool show, int size, int lanes)
{
	spotShow = show;
	spotSize = qBound(0, size, 2);
	spotLanes = qBound(1, lanes, 10);
	if(!show)
	{
		spotBoxes.clear();
		spotHover = -1;
	}
	isUpdate = true;
}

// as a tuning click at the frequency hz (the panorama stays; the filter, with the CW pitch, as a
// click there). The main window has set the mode first.
float Panarama::labelShiftFromFpga() const
{
	return spectrumFramePeriod > 0 ? dbLabelShift + DEV_DISPLAY_REF_DB : levelComp;
}

void Panarama::tuneToHz(double hz)
{
	if(LockScreen || LockFilter)
		return;
	const double x = screenXForHz(hz);
	if(rx2Active())
		panTune2ToX(x);
	else
	{
		panTuneToX(x);
		sFreqFilter1 = snapFilterHz(sFreqFilter1);
		sFilter = sFreqFilter1*2.0/SampleRate;
	}
	isUpdate = true;
}

int Panarama::spotAt(const QPoint &p) const
{
	if(!spotShow)
		return -1;
	// the last drawn on top: from the end
	for(int i = spotBoxes.size() - 1; i >= 0; i--)
		if(spotBoxes[i].r.adjusted(-1, -1, 1, 1).contains(p) && spotBoxes[i].idx < spotMarks.size())
			return spotBoxes[i].idx;
	return -1;
}

// The boxes in lanes from the bottom of the waterfall (its oldest edge) up: each box to the right
// of its signal (to its left at the right edge of the screen), joined to it by a leader with a
// dot; a faint vertical line over the signal through the waterfall. The spots sorted by x go
// into the lowest lane where they clear the box before them (the signal through the box's far
// edge); deeper than the lanes: left out. The box: dark, the border and the callsign in the colour
// of the kind, the kind tag small and grey; faded with the age (alpha).
void Panarama::spotTexClear()
{
	for(auto it = spotTex.begin(); it != spotTex.end(); ++it)
		ctx.texDelete(it.value().id);
	spotTex.clear();
}

// one box as a texture: the dark fill (opaque), the border in the colour of the kind (2 px when
// hovered), the callsign (bold, the colour of the kind), the tag (small, grey) - anti-aliased
Panarama::SpotTex Panarama::spotBoxTex(const SpotMark &m, bool hover, int w, int h)
{
	const qreal dpr = devicePixelRatioF();		// the image in screen pixels (display scale)
	const QString key = QString("%1|%2|%3|%4|%5|%6|%7").arg(m.call, m.tag, m.color.name()).arg(hover).arg(w).arg(spotSize).arg(dpr);
	auto it = spotTex.find(key);
	if(it != spotTex.end())
		return it.value();
	if(spotTex.size() > 400)
		spotTexClear();
	QImage img(qCeil(w*dpr), qCeil(h*dpr), QImage::Format_ARGB32);
	img.setDevicePixelRatio(dpr);				// painted in the widget's pixels
	img.fill(QColor(6, 12, 20));
	{
		QPainter p(&img);
		p.setRenderHint(QPainter::TextAntialiasing, true);
		QColor bc = m.color;
		if(!hover)
			bc = QColor(bc.red()*225/255 + 6*30/255, bc.green()*225/255 + 12*30/255, bc.blue()*225/255 + 20*30/255);
		p.setPen(Qt::NoPen);
		p.setBrush(bc);
		const int bw = hover ? 2 : 1;
		p.drawRect(0, 0, w, bw);
		p.drawRect(0, h - bw, w, bw);
		p.drawRect(0, 0, bw, h);
		p.drawRect(w - bw, 0, bw, h);
		const int PAD = 5;
		QFontMetrics fc(spotCallQf), ft(spotTagQf);
		p.setFont(spotCallQf);
		p.setPen(hover ? m.color : bc);
		const int cy = (h - fc.height())/2 + fc.ascent();
		p.drawText(PAD, cy, m.call);
		const int cw = fc.horizontalAdvance(m.call);
		const int tw = ft.horizontalAdvance(m.tag);
		if(PAD + cw + 6 + tw <= w - PAD)
		{
			p.setFont(spotTagQf);
			p.setPen(QColor(180, 180, 180));
			p.drawText(PAD + cw + 6, (h - ft.height())/2 + ft.ascent(), m.tag);
		}
	}
	SpotTex t;
	t.w = w;
	t.h = h;
	t.id = ctx.texNew();
	ctx.texSampling(t.id, false);			// texel to pixel
	ctx.texImage(t.id, img);				// row 0 = the top of the box
	spotTex.insert(key, t);
	return t;
}

// The boxes in lanes from the bottom of the waterfall (its oldest edge) up: each box to the right
// of its signal (to its left at the right edge of the screen), joined to it by a leader with a
// dot; a faint vertical line over the signal through the waterfall. The spots sorted by x go
// into the lowest lane where they clear the box before them (the signal through the box's far
// edge); deeper than the lanes: left out. The box: an opaque texture (spotBoxTex), faded with
// the age (alpha).
void Panarama::DrawSpots()
{
	spotBoxes.clear();
	if(!spotShow || spotMarks.isEmpty() || width() <= 0 || height() <= 0 || ScaleWindowX <= 0.0)
	{
		spotHover = -1;
		return;
	}
	static const double scale[3] = { 0.85, 1.0, 1.2 };
	const double sc = scale[spotSize];
	if(spotFontSize != spotSize)
	{
		spotTexClear();
		spotCallQf = QFont("Consolas");
		spotCallQf.setStyleHint(QFont::Monospace);
		spotCallQf.setPixelSize(qRound(13*sc));
		spotCallQf.setBold(true);
		spotCallQf.setHintingPreference(QFont::PreferFullHinting);
		spotTagQf = QFont("Consolas");
		spotTagQf.setStyleHint(QFont::Monospace);
		spotTagQf.setPixelSize(qRound(10*sc));
		spotTagQf.setHintingPreference(QFont::PreferFullHinting);
		spotFontSize = spotSize;
	}
	const QFontMetrics fmc(spotCallQf), fmt(spotTagQf);
	const int W = width(), H = height();
	// the waterfall: below the frequency scale (and the 3D picture) to the bottom
	const int wfTop = qRound((1.0 - (posRule - (RULE_HEIGH-1)*ScaleWindowY))/ScaleWindowY) + pan3dHeightPx();
	if(H - wfTop < 24)
		return;
	const int PAD = 5, GAP = 6, LEADER = 14, LANE_GAP = 3, MARGIN = 4;
	const int boxH = fmc.height() + 4;
	const int maxW = qRound(220*sc);

	QVector<QPair<int, int>> vis;		// x (pixels), index
	for(int i = 0; i < spotMarks.size(); i++)
	{
		const double x = screenXForHz(spotMarks[i].hz);
		if(x < -1.0 || x > 1.0)
			continue;
		vis << qMakePair((int)((x + 1.0)/ScaleWindowX), i);
	}
	std::sort(vis.begin(), vis.end(), [](const QPair<int, int> &a, const QPair<int, int> &b) { return a.first < b.first; });
	QVector<int> laneRight;
	for(const auto &v : vis)
	{
		const SpotMark &m = spotMarks[v.second];
		const int w = qBound(40, 2*PAD + fmc.horizontalAdvance(m.call) + 6 + fmt.horizontalAdvance(m.tag), maxW);
		int left = v.first + LEADER;
		const bool flip = (left + w > W - 2);
		if(flip)
			left = v.first - LEADER - w;
		const int footL = flip ? left : v.first;
		const int footR = (flip ? v.first : left + w) + GAP;
		int lane = laneRight.size();
		for(int k = 0; k < laneRight.size(); k++)
			if(footL >= laneRight[k])
			{
				lane = k;
				break;
			}
		if(lane >= spotLanes)
			continue;				// too crowded here
		if(lane == laneRight.size())
			laneRight << 0;
		laneRight[lane] = footR;
		const int bottom = H - MARGIN - lane*(boxH + LANE_GAP);
		const int top = bottom - boxH;
		if(top < wfTop + 2)
			continue;
		spotBoxes << SpotBox { QRect(left, top, w, boxH), v.first, v.second };
	}
	if(spotBoxes.isEmpty())
		return;

	const double sx = ScaleWindowX, sy = ScaleWindowY, z = -0.05;
	auto gx = [sx](double px) { return -1.0 + px*sx; };
	auto gy = [sy](double py) { return 1.0 - py*sy; };
	// over everything (no depth), blended
	const rgl::Context::DrawState saved = ctx.drawState();
	ctx.setDepthTest(false);
	ctx.setDepthWrite(false);
	ctx.setBlend(true);
	// the lines: over the signal through the waterfall, the leader, the dot
	for(const SpotBox &b : spotBoxes)
	{
		const SpotMark &m = spotMarks[b.idx];
		const bool hov = (b.idx == spotHover);
		const double a = qBound(0.0f, m.alpha, 1.0f);
		const QColor &c = m.color;
		const double xs = gx(b.sigX + 0.5);
		const int cyPx = b.r.top() + b.r.height()/2;
		const double cy = gy(cyPx + 0.5);
		const bool flip = b.r.right() < b.sigX;
		const QColor faint(c.red(), c.green(), c.blue(), qBound(0, (int)lround((hov ? 170 : 85)*a), 255));
		const QColor strong(c.red(), c.green(), c.blue(), qBound(0, (int)lround(225*a), 255));
		ctx.line(QPointF(xs, gy(wfTop)), QPointF(xs, gy(H)), z, faint);
		ctx.line(QPointF(xs, cy), QPointF(gx(flip ? b.r.left() + b.r.width() : b.r.left()), cy), z, strong);
		ctx.fillRect(gx(b.sigX - 1), gy(cyPx - 1), gx(b.sigX + 2), gy(cyPx + 2), z, strong);
	}
	// the boxes (textures, 1:1 on whole pixels), the hovered one last (on top)
	QVector<int> order;
	for(int i = 0; i < spotBoxes.size(); i++)
		if(spotBoxes[i].idx != spotHover)
			order << i;
	for(int i = 0; i < spotBoxes.size(); i++)
		if(spotBoxes[i].idx == spotHover)
			order << i;
	for(int i : order)
	{
		const SpotBox &b = spotBoxes[i];
		const SpotMark &m = spotMarks[b.idx];
		const bool hov = (b.idx == spotHover);
		const SpotTex t = spotBoxTex(m, hov, b.r.width(), b.r.height());
		const double x0 = gx(b.r.left()), x1 = gx(b.r.left() + t.w);
		const double yT = gy(b.r.top()), yB = gy(b.r.top() + t.h);
		ctx.texRect(t.id, x0, yB, x1, yT, z, 0.0, 1.0, 1.0, 0.0, QColor::fromRgbF(1.0, 1.0, 1.0, qBound(0.0f, m.alpha, 1.0f)));
	}
	ctx.setDrawState(saved);
}


// Auto RF: the strongest smoothed bin within the passband of the active receiver, dB above the
// noise floor of the view (the 20th percentile, as ATT Auto) - a carrier, a station, a modem in
// the filter; -1000: no spectrum
double Panarama::peakInPassband()
{
	if(!floorBinValid || !devSm.valid || (int)devSm.db.size() != BUFF_SIZE || devSm.spanHz <= 0.0)
		return -1000.0;
	double lo = 0.0, hi = 0.0;
	GetBandFilter(lo, hi);
	const double rx = GetDDSFreq() + (rx2Active() ? filter2Hz() : GetFilter());
	double f0 = rx + qMin(lo, hi), f1 = rx + qMax(lo, hi);
	const double bw = devSm.spanHz / BUFF_SIZE;
	int j0 = (int)floor((f0 - devSm.centerHz)/bw) + BUFF_SIZE/2;
	int j1 = (int)ceil((f1 - devSm.centerHz)/bw) + BUFF_SIZE/2;
	j0 = qBound(0, j0, BUFF_SIZE - 1);
	j1 = qBound(0, j1, BUFF_SIZE - 1);
	if(j1 < j0)
		return -1000.0;
	float mx = -1e9f;
	for(int j = j0; j <= j1; j++)
		mx = qMax(mx, devSm.db[j]);
	return mx - floorBin;
}
