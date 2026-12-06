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

#include "SMeterSDR.h"
#include <QMenu>

inline double dBm_to_Watts(double dBm)
{
	return qPow(10.0, (dBm - 30.0) / 10.0);
}

inline double dBm_to_RMSVolts(double dBm, double impedance)
{
	return qSqrt(dBm_to_Watts(dBm) * impedance);
}

// The receiver scale: S0 (-127 dBm) at the left, S9 +60 dB (-13 dBm) at the right, so that
// S0 .. S9 take almost half of it. (VHF: the values come 20 dB higher, the labels are shifted.)
static const float RX_DBM_LO = -127.0f, RX_DBM_HI = -13.0f;

SMeterSDR::SMeterSDR(QWidget *pOpt, QWidget *parent) : QWidget(parent)
{
	setMouseTracking(true);

	pSmOpt = new SMeterOptions(pOpt);

    ColorParam = pSmOpt->getParam();

	Tx = false;

    RxType = RX_SMETER;
    TxType = TX_MIC_ALC;

    SmType = SMETER;

    isVHF = false;

    pRx = new QAction(tr("Rx"), this);
    pRx->setStatusTip(tr("Rx"));
    pRx->setCheckable(false);

    pTx = new QAction(tr("Tx"), this);
    pTx->setStatusTip(tr("Tx"));
    pTx->setCheckable(false);

	pRxSmeter = new QAction(tr("&S-meter"), this);
	pRxSmeter->setStatusTip(tr("View S-meter"));
	pRxSmeter->setCheckable(true);
	pRxSmeter->setChecked(true);

	pRxAdclMeter = new QAction(tr("&ADC L"), this);
	pRxAdclMeter->setStatusTip(tr("View ADC L"));
	pRxAdclMeter->setCheckable(true);

	pRxAdcrMeter = new QAction(tr("&ADC R"), this);
	pRxAdcrMeter->setStatusTip(tr("View ADC R"));
	pRxAdcrMeter->setCheckable(true);

	pTxMicMeter = new QAction(tr("&Mic / ALC"), this);
	pTxMicMeter->setStatusTip(tr("Microphone level (dBFS) and the ALC gain reduction (dB)"));
	pTxMicMeter->setCheckable(true);
	pTxMicMeter->setChecked(true);

	pTxPwrMeter = new QAction(tr("&Power / SWR"), this);
	pTxPwrMeter->setStatusTip(tr("Output power (W) and SWR, measured by the device"));
	pTxPwrMeter->setCheckable(true);

	pTxOutMeter = new QAction(tr("&Output level"), this);
	pTxOutMeter->setStatusTip(tr("Peak of the TX IQ sent to the device (dBFS); AM / FM: the modulation"));
	pTxOutMeter->setCheckable(true);

	pRxActGroup = new QActionGroup(this);
	pRxActGroup->addAction(pRxSmeter);
	pRxActGroup->addAction(pRxAdclMeter);
	pRxActGroup->addAction(pRxAdcrMeter);

	pTxActGroup = new QActionGroup(this);
	pTxActGroup->addAction(pTxMicMeter);
	pTxActGroup->addAction(pTxPwrMeter);
	pTxActGroup->addAction(pTxOutMeter);

	pMenuRx = new QMenu;
	pMenuRx->addAction(pRxSmeter);
	pMenuRx->addAction(pRxAdclMeter);
	pMenuRx->addAction(pRxAdcrMeter);

	pMenuTx = new QMenu;
	pMenuTx->addAction(pTxMicMeter);
	pMenuTx->addAction(pTxPwrMeter);
	pMenuTx->addAction(pTxOutMeter);

	pRx->setMenu(pMenuRx);
	pTx->setMenu(pMenuTx);

	pImgBackground = new QPixmap(":images/background.png");
	pImgCursor = new QPixmap(":images/cursor.png");
	pImgCursorShadow = new QPixmap(":images/cursorImg.png");
	pImgSql = new QPixmap(":images/Sql.png");
	pPenLines = new QPen;
	pPenLines->setStyle(Qt::SolidLine);
	pPenLines->setWidth(1);
	pFontScale = new QFont(font());
	pFontScale->setPointSize(7);
	pFontMainNum = new QFont(font());
	pFontMainNum->setPointSize(10);

	pFontM = new QFontMetrics((*pFontScale));
	pPainter = new QPainter(this);

	pLineGradient = new QLinearGradient;

	setMinimumSize(200, 36);
	setFixedHeight(36);
	resize(400, 36);

	dBmValDraw = -140;
	dBmVal = -140;
	dBmLimitsCnt = 0;

	dBmValMin = -140;
	dBmValMax = -140;

    AdclVal = -100;
    AdclValMin = -100;
    AdclValMax = -100;
    AdclValDraw = -100;
    AdclLimitsCnt = 0;

    AdcrVal = -100;
    AdcrValMin = -100;
    AdcrValMax = -100;
    AdcrValDraw = -100;
    AdcrLimitsCnt = 0;

    MicVal = -30;
    MicValMin = -30;
    MicValMax = -20;
    MicValDraw = -30;
    MicLimitsCnt = 0;

    PowerVal = 0;
    PowerValMin = 0;
    PowerValMax = 0;
    PowerValDraw = 0;
    PowerLimitsCnt = 0;

    SWRVal = 1;
    SWRValMin = 1;
    SWRValMax = 1;
    SWRValDraw = 1;
    SWRLimitsCnt = 1;

    chMic.init(-60.0f);
    chAlc.init(0.0f);
    chPwr.init(0.0f);
    chSwr.init(1.0f);
    chI.init(-120.0f);
    chQ.init(-120.0f);
    chSnr.init(-5.0f);
    fdvActive = false;
    rxTypeBeforeFdv = RX_SMETER;
    fdvSync = 0;
    pwrFullScale = 10.0f;

	SqlOn = false;
	SqlVal = -100;
	sSql = getPosFromDbm(SqlVal);
	dSql = 0.0f;

	// the write index is "cnt & DBM_BUF_SIZE" (255 = a mask): 0..255, 256 values. The arrays
	// had 255 - every lap wrote one float past the end, which broke the heap; found at the exit
	// (the crash in delete[] of these buffers)
	pBuffDbm = new float[DBM_BUF_SIZE + 1];
	pBuffAdcl = new float[DBM_BUF_SIZE + 1];
	pBuffAdcr = new float[DBM_BUF_SIZE + 1];
	pBuffMic = new float[DBM_BUF_SIZE + 1];
	pBuffPower = new float[DBM_BUF_SIZE + 1];
	pBuffSWR = new float[DBM_BUF_SIZE + 1];
	for(int i = 0; i <= DBM_BUF_SIZE; i++)
	{
		pBuffDbm[i] = -140;
		pBuffAdcl[i] = -100;
		pBuffAdcr[i] = -100;
		pBuffMic[i] = -30;
		pBuffPower[i] = 0;
		pBuffSWR[i] = 1.0;
	}

	startTimer(25);
	timerChangeDbmVal.start(5);
	connect(&timerChangeDbmVal, SIGNAL(timeout()), this, SLOT(setChangeDbmVal()));
	connect(&timerChangeDbmVal, SIGNAL(timeout()), this, SLOT(setChangeDbmLimits()));
	connect(pSmOpt, SIGNAL(changedParam(SM_PARAM)), this, SLOT(setColorParam(SM_PARAM)));
	connect(pRxActGroup, SIGNAL(triggered(QAction *)), this, SLOT(GetRxType(QAction *)));
	connect(pTxActGroup, SIGNAL(triggered(QAction *)), this, SLOT(GetTxType(QAction *)));

	pSmOpt->show();
}

SMeterSDR::~SMeterSDR()
{
	qDebug() << "SMeterSDR: destructor (images)";
	delete pImgBackground;
	delete pImgCursorShadow;
	delete pImgCursor;
	delete pImgSql;
	qDebug() << "SMeterSDR: destructor (pen, fonts)";
	delete pPenLines;
	delete pFontScale;
	delete pFontM;
	qDebug() << "SMeterSDR: destructor (painter)";
	delete pPainter;
	qDebug() << "SMeterSDR: destructor (buffers)";
	delete[] pBuffDbm;
	delete[] pBuffAdcl;
	delete[] pBuffAdcr;
	delete[] pBuffMic;
	delete[] pBuffPower;
	delete[] pBuffSWR;
	qDebug() << "SMeterSDR: destructor (options)";
	delete pSmOpt;
	qDebug() << "SMeterSDR: destructor done";
}

void SMeterSDR::paintEvent(QPaintEvent *event)
{
	switch(SmType)
	{
	case ADCL:
		drawAdcL();
		break;
	case ADCR:
		drawAdcR();
		break;
	case MIC_METER:
		drawMic();
		break;
	case PWR_METER:
		drawPower();
		break;
	case SWR_METER:
		drawSWR();
		break;
	case DUAL_MIC_ALC:
		drawMicAlc();
		break;
	case DUAL_PWR_SWR:
		drawPwrSwr();
		break;
	case DUAL_IQ:
		drawIq();
		break;
	default:
		drawDbm();
		break;
	}
}

void SMeterSDR::resizeEvent(QResizeEvent *event)
{
	float Len = width() - 2*OFFSET;
	StepdBm = Len*20.0f/(RX_DBM_HI - RX_DBM_LO);
	StepLevel = Len / 4.0;
	StepS = StepdBm/(20.0/6.0);
	sSql = getPosFromDbm(SqlVal);
	dSql = 0.0f;
}

void SMeterSDR::timerEvent(QTimerEvent *event)
{
	update();
}

void SMeterSDR::mouseMoveEvent(QMouseEvent *event)
{
	float x = event->position().x();

	if(SqlOn)
	{
		if((x >= (sSql+dSql -3)) && (x < ((sSql+dSql+2))))
			setCursor(Qt::SplitHCursor);
		else
			setCursor(Qt::ArrowCursor);
	}
}

// No menu on the right button: the modes are switched with the left one
void SMeterSDR::contextMenuEvent(QContextMenuEvent *event)
{
	event->accept();
}

// Left click: the next mode, in a circle. RX: dBm + S -> dBm -> S; TX: Mic / ALC ->
// Power / SWR -> Output level (the mode of each is kept, as before)
void SMeterSDR::mousePressEvent(QMouseEvent *event)
{
	if(event->button() != Qt::LeftButton)
	{
		QWidget::mousePressEvent(event);
		return;
	}
	if(Tx)
	{
		METER_TX_TYPE next = (TxType == TX_MIC_ALC) ? TX_PWR_SWR
		                   : (TxType == TX_PWR_SWR || TxType == TX_PWR_SWR_OLD) ? TX_OUT_METER : TX_MIC_ALC;
		SetTxType((int)next);
	}
	else
	{
		// receiving: dBm + S -> dBm only -> S only (FreeDV: -> its meter -> dBm + S ...)
		METER_RX_TYPE next = (RxType == RX_SMETER) ? RX_DBM_ONLY : (RxType == RX_DBM_ONLY) ? RX_S_ONLY
		                   : (RxType == RX_S_ONLY && fdvActive) ? RX_FDV : RX_SMETER;
		SetRxType((int)next);
	}
	update();
	event->accept();
}

void SMeterSDR::setColorParam(SM_PARAM param)
{
	ColorParam = param;
}

// With the S scale (dual and S only): S0 .. S9 on the first 2/3 of the length, S9 .. +60 dB on
// the last 1/3 (two linear parts, the readings stay right). dBm only: linear.
float SMeterSDR::getPosFromDbm(float dBm)
{
	float Len = width() - 2*OFFSET;
	float v = qBound(RX_DBM_LO, dBm, RX_DBM_HI);
	if(RxType == RX_DBM_ONLY)
		return OFFSET + Len*((v - RX_DBM_LO)/(RX_DBM_HI - RX_DBM_LO));
	const float s9 = -73.0f;
	if(v <= s9)
		return OFFSET + Len*(2.0f/3.0f)*((v - RX_DBM_LO)/(s9 - RX_DBM_LO));
	return OFFSET + Len*(2.0f/3.0f + (1.0f/3.0f)*((v - s9)/(RX_DBM_HI - s9)));
}

float SMeterSDR::getPosFromAdcl(float val)
{
	float Len = width() - 2*OFFSET;
	return (OFFSET + Len*((120.0f + val)/120.0f));
}

float SMeterSDR::getPosFromAdcr(float val)
{
	float Len = width() - 2*OFFSET;
	return (OFFSET + Len*((120.0f + val)/120.0f));
}

float SMeterSDR::getAdclMin()
{
	float val = pBuffAdcl[0];
	for(int i = 1; i <= DBM_BUF_SIZE; i++)
	{
		if(val > pBuffAdcl[i])
			val = pBuffAdcl[i];
	}
	return val;
}
float SMeterSDR::getAdcrMin()
{
	float val = pBuffAdcr[0];
	for(int i = 1; i <= DBM_BUF_SIZE; i++)
	{
		if(val > pBuffAdcr[i])
			val = pBuffAdcr[i];
	}
	return val;
}
float SMeterSDR::getAdclMax()
{
	float val = pBuffAdcl[0];
	for(int i = 1; i <= DBM_BUF_SIZE; i++)
	{
		if(val < pBuffAdcl[i])
			val = pBuffAdcl[i];
	}
	return val;
}
float SMeterSDR::getAdcrMax()
{
	float val = pBuffAdcr[0];
	for(int i = 1; i <= DBM_BUF_SIZE; i++)
	{
		if(val < pBuffAdcr[i])
			val = pBuffAdcr[i];
	}
	return val;
}

float SMeterSDR::getPosFromMic(float val)
{
	float Len = (width() - 2*OFFSET);
	if(val < 0)
		return (OFFSET + Len*((40.0f + val - 10)/40.0f));
	else
	{
		if(val > 3)
			val = 3;

		val = val*10.0/3.0;

		return (OFFSET + Len*((40.0f + val-10)/40.0f));
	}
}

float SMeterSDR::getMicMin()
{
	float val = pBuffMic[0];
	for(int i = 1; i <= DBM_BUF_SIZE; i++)
	{
		if(val > pBuffMic[i])
			val = pBuffMic[i];
	}
	return val;
}

float SMeterSDR::getMicMax()
{
	float val = pBuffMic[0];
	for(int i = 1; i <= DBM_BUF_SIZE; i++)
	{
		if(val < pBuffMic[i])
			val = pBuffMic[i];
	}
	return val;
}

float SMeterSDR::getPosFromPower(float val)
{
	float Len = width() - 2*OFFSET;
	return (OFFSET + Len*(val/50.0f));
}

float SMeterSDR::getPowerMin()
{
	float val = pBuffPower[0];
	for(int i = 1; i <= DBM_BUF_SIZE; i++)
	{
		if(val > pBuffPower[i])
			val = pBuffPower[i];
	}
	return val;
}

float SMeterSDR::getPowerMax()
{
	float val = pBuffPower[0];
	for(int i = 1; i <= DBM_BUF_SIZE; i++)
	{
		if(val < pBuffPower[i])
			val = pBuffPower[i];
	}
	return val;
}

float SMeterSDR::getPosFromSWR(float val)
{
	float Len = (width() - 2*OFFSET)/2;
	if(val <= 3)
	{
		return (OFFSET + Len*((-1 + val)/2.0f));
	}
	else
	{
		if(val > 11)
			val = 11;

		val -= 3;

		return (OFFSET + Len*(val/8.0f) + Len);
	}
}

float SMeterSDR::getSWRMin()
{
	float val = pBuffSWR[0];
	for(int i = 1; i <= DBM_BUF_SIZE; i++)
	{
		if(val > pBuffSWR[i])
			val = pBuffSWR[i];
	}
	return val;
}

float SMeterSDR::getSWRMax()
{
	float val = pBuffSWR[0];
	for(int i = 1; i <= DBM_BUF_SIZE; i++)
	{
		if(val < pBuffSWR[i])
			val = pBuffSWR[i];
	}
	return val;
}

void SMeterSDR::setValRnd()
{
	SWRVal = 3.5;
}

void SMeterSDR::setChangeDbmVal()
{
	float step = 0.7;
	if(dBmValDraw < dBmVal)
	{
			if(dBmValDraw+3*step < dBmVal)
				dBmValDraw += 3*step;
			else
				dBmValDraw = dBmVal;
	}
	else if(dBmValDraw > dBmVal)
	{
			if(dBmValDraw-0.5*step > dBmVal)
				dBmValDraw -= 0.5*step;
			else
				dBmValDraw = dBmVal;
	}
	dBmLimitsCnt++;
	dBmLimitsCnt &= DBM_BUF_SIZE;
	pBuffDbm[dBmLimitsCnt] = dBmValDraw;
	step = 0.3;
	if(AdclValDraw < AdclVal)
	{
		if(AdclValDraw+3*step < AdclVal)
			AdclValDraw += 3*step;
		else
			AdclValDraw = AdclVal;
	}
	else if(AdclValDraw > AdclVal)
	{
		if(AdclValDraw-step > AdclVal)
			AdclValDraw -= step;
		else
			AdclValDraw = AdclVal;
	}
	AdclLimitsCnt++;
	AdclLimitsCnt &= DBM_BUF_SIZE;
	pBuffAdcl[AdclLimitsCnt] = AdclValDraw;

	step = 0.3;
	if(AdcrValDraw < AdcrVal)
	{
		if(AdcrValDraw+3*step < AdcrVal)
			AdcrValDraw += 3*step;
		else
			AdcrValDraw = AdcrVal;
	}
	else if(AdcrValDraw > AdcrVal)
	{
		if(AdcrValDraw-step > AdcrVal)
			AdcrValDraw -= step;
		else
			AdcrValDraw = AdcrVal;
	}
	AdcrLimitsCnt++;
	AdcrLimitsCnt &= DBM_BUF_SIZE;
	pBuffAdcr[AdcrLimitsCnt] = AdcrValDraw;

	step = 0.1;
	if(MicValDraw < MicVal)
	{
		if(MicValDraw+3*step < MicVal)
			MicValDraw += 3*step;
		else
			MicValDraw = MicVal;
	}
	else if(MicValDraw > MicVal)
	{
		if(MicValDraw-step > MicVal)
			MicValDraw -= step;
		else
			MicValDraw = MicVal;
	}
	MicLimitsCnt++;
	MicLimitsCnt &= DBM_BUF_SIZE;
	pBuffMic[MicLimitsCnt] = MicValDraw;

	// the TX meters (every 5 ms): level meters rise at once and fall slowly; the ALC gain
	// goes down at once and returns slowly
	chMic.tick(0.1f, true);                     // 20 dB/s
	chAlc.tick(-0.03f, false);                  // 6 dB/s back
	chPwr.tick(0.004f*pwrFullScale, true);      // 80 % of the scale per second
	chSwr.tick(0.01f, true);
	chI.tick(0.1f, true);
	chQ.tick(0.1f, true);
	chSnr.tick(0.02f, true);                    // 4 dB/s down
}

void SMeterSDR::DualCh::tick(float fall, bool peakHigh)
{
	if(peakHigh)
	{
		if(val >= draw)
			draw = val;
		else
			draw = (draw - fall > val) ? draw - fall : val;
	}
	else
	{
		// the ALC gain: down (more reduction) at once, back up slowly ('fall' negative)
		if(val <= draw)
			draw = val;
		else
			draw = (draw - fall < val) ? draw - fall : val;
	}
	idx = (idx + 1) & DBM_BUF_SIZE;
	buf[idx] = draw;
	peak = buf[0];
	for(int i = 1; i <= DBM_BUF_SIZE; i++)
		if(peakHigh ? buf[i] > peak : buf[i] < peak)
			peak = buf[i];
}

void SMeterSDR::setChangeDbmLimits()
{
	float step = 0.3;

	if(dBmValMin < getdBmMin())
	{
		if(dBmValMin+step < getdBmMin())
			dBmValMin += step;
		else
			dBmValMin = getdBmMin();
	}
	else if(dBmValMin > getdBmMin())
	{
			dBmValMin = getdBmMin();
	}

	if(dBmValMax < getDbmMax())
	{
			dBmValMax = getDbmMax();
	}
	else if(dBmValMax >= getDbmMax())
	{
		if(dBmValMax-step > getDbmMax())
			dBmValMax -= step;
		else
			dBmValMax = getDbmMax();
	}

	if(AdclValMin < getAdclMin())
	{
		if(AdclValMin+step < getAdclMin())
			AdclValMin += step;
		else
			AdclValMin = getAdclMin();
	}
	else if(AdclValMin > getAdclMin())
	{
			AdclValMin = getAdclMin();
	}

	if(AdclValMax < getAdclMax())
	{
			AdclValMax = getAdclMax();
	}
	else if(AdclValMax >= getAdclMax())
	{
		if(AdclValMax-step > getAdclMax())
			AdclValMax -= step;
		else
			AdclValMax = getAdclMax();
	}

	if(AdcrValMin < getAdcrMin())
	{
		if(AdcrValMin+step < getAdcrMin())
			AdcrValMin += step;
		else
			AdcrValMin = getAdcrMin();
	}
	else if(AdcrValMin > getAdcrMin())
	{
			AdcrValMin = getAdcrMin();
	}

	if(AdcrValMax < getAdcrMax())
	{
			AdcrValMax = getAdcrMax();
	}
	else if(AdcrValMax >= getAdcrMax())
	{
		if(AdcrValMax-step > getAdcrMax())
			AdcrValMax -= step;
		else
			AdcrValMax = getAdcrMax();
	}

	if(MicValMin < getMicMin())
	{
		if(MicValMin+step < getMicMin())
			MicValMin += step;
		else
			MicValMin = getMicMin();
	}
	else if(MicValMin > getMicMin())
	{
			MicValMin = getMicMin();
	}

	if(MicValMax < getMicMax())
	{
			MicValMax = getMicMax();
	}
	else if(MicValMax >= getMicMax())
	{
		if(MicValMax-step > getMicMax())
			MicValMax -= step;
		else
			MicValMax = getMicMax();
	}
}

float SMeterSDR::getdBmMin()
{
	float val = pBuffDbm[0];
	for(int i = 1; i <= DBM_BUF_SIZE; i++)
	{
		if(val > pBuffDbm[i])
			val = pBuffDbm[i];
	}
	return val;
}

float SMeterSDR::getDbmMax()
{
	float val = pBuffDbm[0];
	for(int i = 1; i <= DBM_BUF_SIZE; i++)
	{
		if(val < pBuffDbm[i])
			val = pBuffDbm[i];
	}
	return val;
}

QString SMeterSDR::dBmToText()
{
    QString strV;
    if(dBmValDraw <= -127+3)
        strV = "S0";
    else if(dBmValDraw <= -121+3)
        strV = "S1";
    else if(dBmValDraw <= -115+3)
        strV = "S2";
    else if(dBmValDraw <= -109+3)
        strV = "S3";
    else if(dBmValDraw <= -103+3)
        strV = "S4";
    else if(dBmValDraw <= -97+3)
        strV = "S5";
    else if(dBmValDraw <= -91+3)
        strV = "S6";
    else if(dBmValDraw <= -85+3)
        strV = "S7";
    else if(dBmValDraw <= -79+3)
        strV = "S8";
    else if(dBmValDraw <= -73+3)
        strV = "S9";
    else if(dBmValDraw <= -73+5+2.5)
        strV = "S9 +5";
    else if(dBmValDraw <= -73+10+2.5)
        strV = "S9 +10";
    else if(dBmValDraw <= -73+15+2.5)
        strV = "S9 +15";
    else if(dBmValDraw <= -73+20+2.5)
        strV = "S9 +20";
    else if(dBmValDraw <= -73+25+2.5)
        strV = "S9 +25";
    else if(dBmValDraw <= -73+30+2.5)
        strV = "S9 +30";
    else if(dBmValDraw <= -73+35+2.5)
        strV = "S9 +35";
    else if(dBmValDraw <= -73+40+2.5)
        strV = "S9 +40";
    else if(dBmValDraw <= -73+45+2.5)
        strV = "S9 +45";
    else if(dBmValDraw <= -73+50+2.5)
        strV = "S9 +50";
    else if(dBmValDraw <= -73+55+2.5)
        strV = "S9 +55";
    else if(dBmValDraw <= -73+60+2.5)
        strV = "S9 +60";
    else if(dBmValDraw <= -73+65+2.5)
        strV = "S9 +65";
    else if(dBmValDraw <= -73+70+2.5)
        strV = "S9 +70";
    else if(dBmValDraw <= -73+75+2.5)
        strV = "S9 +75";
    else
        strV = "S9 +80";

    return strV;
}

void SMeterSDR::drawDbm()
{
	if(RxType == RX_FDV)
		drawFdv();
	else
		drawRxSingle(false);        // see drawRx: the mode is RxType
}

// ---- FreeDV -------------------------------------------------------------------------------------

void SMeterSDR::SetFdv(bool on, const QString &mode)
{
	fdvMode = mode;
	if(on && !fdvActive)
	{
		fdvActive = true;
		rxTypeBeforeFdv = (RxType == RX_FDV) ? RX_SMETER : RxType;
		RxType = RX_FDV;
		fdvSync = 0;
		fdvCall.clear();
		chSnr.val = -5.0f;
	}
	else if(!on && fdvActive)
	{
		fdvActive = false;
		if(RxType == RX_FDV)
			RxType = rxTypeBeforeFdv;
	}
	sSql = getPosFromDbm(SqlVal);
	update();
}

void SMeterSDR::SetFdvStatus(bool sync, double snrDb, const QString &callsign)
{
	fdvSync = sync ? 1 : 0;
	chSnr.val = sync ? (float)qBound(-5.0, snrDb, 30.0) : -5.0f;
	fdvCall = callsign;
}

// SNR: -5 .. 30 dB (3 kHz); red below 3 dB (no copy), green above
float SMeterSDR::getPosFromSnr(float db)
{
	float Len = width() - 2*OFFSET;
	return OFFSET + Len*((qBound(-5.0f, db, 30.0f) + 5.0f)/35.0f);
}

// FreeDV receive: SNR on the upper scale (as the S-meter's dBm scale), below it the sync lamp
// and the mode with the last callsign received
void SMeterSDR::drawFdv()
{
	pPainter->begin(this);
		pPainter->setRenderHint(QPainter::TextAntialiasing);
		const int w = width();
		const int h = height();
		pLineGradient->setColorAt(0.0, ColorParam.ColorSmBackTopColor);
		pLineGradient->setColorAt(1.0, ColorParam.ColorSmBackBottColor);
		pLineGradient->setStart(0, 0);
		pLineGradient->setFinalStop(0, h);
		pPainter->setBrush((*pLineGradient));
		pPainter->setPen(Qt::black);
		pPainter->drawRect(0, 0, w-1, h-1);
		const QString txSnr = fdvSync ? QString("SNR %1dB").arg(chSnr.draw, 0, 'f', 1) : QString("SNR --");
		QFontMetrics fmMain((*pFontMainNum));
		const int clear = fmMain.horizontalAdvance("SNR -00.0dB") + 4;
		// the scale line: red below 3 dB
		const float x3 = getPosFromSnr(3.0f);
		pPenLines->setWidth(1);
		pPainter->setBrush(Qt::NoBrush);
		pPenLines->setColor(ColorParam.ColorSmLinesHigh);
		pPainter->setPen((*pPenLines));
		pPainter->drawLine(OFFSET, 17, x3, 17);
		pPenLines->setColor(ColorParam.ColorSmLinesLow);
		pPainter->setPen((*pPenLines));
		pPainter->drawLine(x3, 17, w - OFFSET, 17);
		pPainter->setFont((*pFontScale));
		for(int d = -5; d <= 30; d += 5)
		{
			const float x = getPosFromSnr((float)d);
			const bool lng = (d % 10 == 0);
			pPenLines->setColor(d < 3 ? ColorParam.ColorSmLinesHigh : ColorParam.ColorSmLinesLow);
			pPenLines->setWidth(lng ? 2 : 1);
			pPainter->setPen((*pPenLines));
			pPainter->drawLine(x, 17, x, lng ? 13 : 15);
			if(!lng)
				continue;
			const QString l = QString::number(d);
			const int tw = pFontM->horizontalAdvance(l);
			float xt = x - tw/2.0f;
			if(xt + tw > w - 3)
				xt = w - 3 - tw;
			if(xt < clear)
				continue;
			pPenLines->setWidth(1);
			pPenLines->setColor(Qt::black);
			pPainter->setPen((*pPenLines));
			pPainter->drawText(xt + 1, 10, l);
			pPenLines->setColor(ColorParam.ColorSmScaleNum);
			pPainter->setPen((*pPenLines));
			pPainter->drawText(xt, 9, l);
		}
		// the sync lamp at the right of the lower half
		const QRect lamp(w - 74, 21, 70, 12);
		pPainter->setPen(QPen(QColor(0, 0, 0)));
		pPainter->setBrush(fdvSync ? QColor(60, 190, 60) : QColor(70, 70, 70));
		pPainter->drawRect(lamp);
		pPainter->setFont((*pFontScale));
		pPainter->setPen(fdvSync ? QColor(0, 0, 0) : QColor(170, 170, 170));
		pPainter->drawText(lamp, Qt::AlignCenter, fdvSync ? "SYNC" : "NO SYNC");
		// the texts: SNR at the top left, the mode and the callsign at the bottom left
		const QString txCall = fdvMode + (fdvCall.isEmpty() ? QString() : "  " + fdvCall);
		pPainter->setFont((*pFontMainNum));
		pPenLines->setWidth(1);
		pPenLines->setColor(Qt::black);
		pPainter->setPen((*pPenLines));
		pPainter->drawText(3, 12, txSnr);
		pPainter->drawText(3, 35, txCall);
		pPenLines->setColor(ColorParam.ColorSmDbmNum);
		pPainter->setPen((*pPenLines));
		pPainter->drawText(2, 11, txSnr);
		pPainter->drawText(2, 34, txCall);
		// the pointer (with sync only)
		if(fdvSync)
		{
			int r, g, b, a;
			ColorParam.ColorSmLimitColor.getRgb(&r, &g, &b, &a);
			pPainter->setPen(Qt::NoPen);
			pPainter->setBrush(QBrush(QColor(r, g, b, 150), Qt::SolidPattern));
			pPainter->drawRect(QRectF(getPosFromSnr(chSnr.draw), 14, getPosFromSnr(chSnr.peak) - getPosFromSnr(chSnr.draw), 3));
			const float pos = getPosFromSnr(chSnr.draw);
			pPenLines->setColor(ColorParam.ColorSmCursorBorderColor);
			pPainter->setPen((*pPenLines));
			pPainter->setBrush(ColorParam.ColorSmCursorColor);
			pPainter->drawRect(QRectF(pos - 1, 3, 3, 14));
			pPainter->drawPixmap(qRound(pos) + 3, 3, 3, 14, (*pImgCursorShadow));
		}
	pPainter->end();
}

// The receiver meter. RxType: RX_SMETER = two scales (dBm above the line, S below), RX_DBM_ONLY
// = the dBm scale only, RX_S_ONLY = the S scale only (the single scale is under the line, the
// value at the top left). All on the same positions (getPosFromDbm).
void SMeterSDR::drawRxSingle(bool)
{
	const int mode = (int)RxType;
	const bool dual = (mode != RX_DBM_ONLY && mode != RX_S_ONLY);
	const bool sScale = (mode != RX_DBM_ONLY);          // the S scale is drawn (under the line)
	const bool dbmScale = (mode != RX_S_ONLY);          // the dBm scale is drawn
	pPainter->begin(this);
		pPainter->setRenderHint(QPainter::TextAntialiasing);
		const int w = width();
		const int h = height();
		pLineGradient->setColorAt(0.0, ColorParam.ColorSmBackTopColor);
		pLineGradient->setColorAt(1.0, ColorParam.ColorSmBackBottColor);
		pLineGradient->setStart(0, 0);
		pLineGradient->setFinalStop(0, h);
		pPainter->setBrush((*pLineGradient));
		pPainter->setPen(Qt::black);
		pPainter->drawRect(0, 0, w-1, h-1);
		if(SqlOn)
		{
			pPenLines->setColor(ColorParam.ColorSmSQLBorderColor);
			pPainter->setPen((*pPenLines));
			pPainter->setBrush(ColorParam.ColorSmSQLCursorColor);
			pPainter->drawRect(sSql + dSql -3, 2, 3, h-4);
		}

		// the texts: dBm and S units
		const QString txDbm = QString::number(isVHF ? dBmValDraw - 20 : dBmValDraw, 'f', 1) + "dBm";
		const QString txS = dBmToText();
		const QString txTop = (mode == RX_S_ONLY) ? txS : txDbm;
		QFontMetrics fmMain((*pFontMainNum));
		const int clearTop = fmMain.horizontalAdvance("-000.0dBm") + 4;     // the labels keep clear of the texts
		const int clearBot = dual ? fmMain.horizontalAdvance("S9 +60") + 4 : 0;

		// the line: green; red from S9 on the S scale
		const float xS9 = getPosFromDbm(-73);
		pPenLines->setWidth(1);
		pPainter->setBrush(Qt::NoBrush);
		pPenLines->setColor(ColorParam.ColorSmLinesLow);
		pPainter->setPen((*pPenLines));
		pPainter->drawLine(OFFSET, 17, w - OFFSET, 17);
		pPainter->drawLine(OFFSET, 19, sScale ? xS9 : w - OFFSET, 19);
		if(sScale)
		{
			pPenLines->setColor(ColorParam.ColorSmLinesHigh);
			pPainter->setPen((*pPenLines));
			pPainter->drawLine(xS9, 19, w - OFFSET, 19);
		}
		pPenLines->setColor(Qt::black);
		pPainter->setPen((*pPenLines));
		pPainter->drawLine(OFFSET, 18, w - OFFSET, 18);

		pPainter->setFont((*pFontScale));
		// one tick with its label; upper: above the line (the dual meter's dBm scale)
		auto tick = [&](float dbm, const QString &label, bool longTick, bool red, bool upper, int clear) {
			const float x = getPosFromDbm(dbm);
			pPenLines->setColor(red ? ColorParam.ColorSmLinesHigh : ColorParam.ColorSmLinesLow);
			pPenLines->setWidth(longTick ? 2 : 1);
			pPainter->setPen((*pPenLines));
			if(upper)
				pPainter->drawLine(x, 17, x, longTick ? 13 : 15);
			else
				pPainter->drawLine(x, 19, x, longTick ? 23 : 21);
			if(label.isEmpty())
				return;
			const int tw = pFontM->horizontalAdvance(label);
			float xt = x - tw/2.0f;
			if(xt + tw > w - 3)
				xt = w - 3 - tw;            // the last label (+60) inside the meter
			if(xt < clear || xt < 2)
				return;
			const int yb = upper ? 9 : 33;
			pPenLines->setWidth(1);
			pPenLines->setColor(Qt::black);
			pPainter->setPen((*pPenLines));
			pPainter->drawText(xt + 1, yb + 1, label);
			pPenLines->setColor(ColorParam.ColorSmScaleNum);
			pPainter->setPen((*pPenLines));
			pPainter->drawText(xt, yb, label);
		};
		if(dbmScale)
		{
			// dBm: a tick every 10 dB, a number every 20 dB; no red part
			const int vhf = isVHF ? 20 : 0;
			const bool upper = dual;
			for(int d = -120; d <= -20; d += 10)
				tick((float)d, (d % 20 == 0) ? QString::number(d - vhf) : QString(), d % 20 == 0, false, upper,
				     upper ? clearTop : 0);
		}
		if(sScale)
		{
			// S: S1 .. S9 every 6 dB (numbers: S1, S3 .. S9 on the dual meter, 1 .. 9 alone),
			// then +10 .. +60 (numbers every 20 dB), red from S9
			for(int k = 1; k <= 9; k++)
			{
				QString l;
				if(dual)
					l = (k & 1) ? "S" + QString::number(k) : QString();
				else
					l = QString::number(k);
				tick((float)(-127 + 6*k), l, (k & 1) != 0 || !dual, k == 9, false, dual ? clearBot : 0);
			}
			for(int k = 10; k <= 60; k += 10)
				tick((float)(-73 + k), (k % 20 == 0) ? "+" + QString::number(k) : QString(), k % 20 == 0, true, false,
				     dual ? clearBot : 0);
		}

		// the values: the top left; the dual meter: S units at the bottom left
		pPainter->setFont((*pFontMainNum));
		pPenLines->setWidth(1);
		pPenLines->setColor(Qt::black);
		pPainter->setPen((*pPenLines));
		pPainter->drawText(3, 12, txTop);
		if(dual)
			pPainter->drawText(3, 35, txS);
		pPenLines->setColor(ColorParam.ColorSmDbmNum);
		pPainter->setPen((*pPenLines));
		pPainter->drawText(2, 11, txTop);
		if(dual)
			pPainter->drawText(2, 34, txS);

		// the limit bar and the pointer
		pPainter->setPen(Qt::NoPen);
		int r, g, b, a;
		ColorParam.ColorSmLimitColor.getRgb(&r, &g, &b, &a);
		pPainter->setBrush(QBrush(QColor(r,g,b,150), Qt::SolidPattern));
		pPainter->drawRect(getPosFromDbm(dBmValMin), 15, getPosFromDbm(dBmValMax)-getPosFromDbm(dBmValMin), 7);
		float pos = getPosFromDbm(dBmValDraw);
		pPenLines->setColor(ColorParam.ColorSmCursorBorderColor);
		pPainter->setPen((*pPenLines));
		pPainter->setBrush(ColorParam.ColorSmCursorColor);
		pPainter->drawRect(pos, 5, 3, 27);
		pPainter->drawPixmap(pos+4, 5, 3, 27, (*pImgCursorShadow));
	pPainter->end();
}

void SMeterSDR::SetSMeterVal(double Value)
{
    if(isVHF)
        Value += 20;

	if(Value < -150)
		dBmVal = -150;
	else if(Value > 10)
		dBmVal = 10;
	else
		dBmVal = Value;
}
// ADC L / R: the peaks of the receiver IQ input (RX0 from the device), dBFS. The left channel
// is Q, the right one I (the order of the receiver DSP input).
void SMeterSDR::SetAdcLMeterVal(double Value)
{
	chQ.val = (float)qBound(-120.0, Value, 0.0);
	if(Value < -120)
		AdclVal = -120;
	else if(Value > 0)
		AdclVal = 0;
	else
		AdclVal = Value;
}

void SMeterSDR::SetAdcRMeterVal(double Value)
{
	chI.val = (float)qBound(-120.0, Value, 0.0);
	if(Value < -120)
		AdcrVal = -120;
	else if(Value > 0)
		AdcrVal = 0;
	else
		AdcrVal = Value;
}

void SMeterSDR::SetMicMeterVal(double Value)
{
	if(Value < -30)
		MicVal = -30;
	else if(Value > 3)
		MicVal = 3;
	else
		MicVal = Value;
}
void SMeterSDR::SetPowerMeterVal(double Value)
{
	chPwr.val = (float)qMax(0.0, Value);
	{
		// the power scale grows with the power seen: 5, 10, 20, 50, 100 W
		static const float fs[] = { 5.0f, 10.0f, 20.0f, 50.0f, 100.0f };
		for(float f : fs)
			if(chPwr.val <= f || f == 100.0f)
			{
				if(f > pwrFullScale)
					pwrFullScale = f;
				break;
			}
	}
	if(Value < 0)
		PowerVal = 0;
	else if(Value > 50)
		PowerVal = 50;
	else
		PowerVal = Value;
}
void SMeterSDR::SetSwrMeterVal(double Value)
{
	chSwr.val = (float)qBound(1.0, Value, 9.9);
	if(Value < 1)
		SWRVal = 1;
	else if(Value > 11)
		SWRVal = 11;
	else
        SWRVal = Value;
}

void SMeterSDR::SetAlcMeterVal(double gainDb)
{
	chAlc.val = (float)qBound(-20.0, gainDb, 0.0);
}

void SMeterSDR::SetMicLevelVal(double dBfs)
{
	chMic.val = (float)qBound(-60.0, dBfs, 6.0);
}

SMeterSDR::SMETER_TYPE SMeterSDR::txSmType(METER_TX_TYPE t) const
{
	switch(t)
	{
	case TX_PWR_SWR:
	case TX_PWR_SWR_OLD:
		return DUAL_PWR_SWR;
	case TX_OUT_METER:
		return MIC_METER;
	case TX_MIC_ALC:
	default:
		return DUAL_MIC_ALC;
	}
}

void SMeterSDR::SetTx(bool state)
{
	Tx = state;
	if(Tx)
	{
		SmType = txSmType(TxType);
	}
	else
	{
		SmType = SMETER;            // the RX mode: RxType (dual / dBm / S), see paintEvent
	}
}
void SMeterSDR::SetTxType(int type)
{
	if(!Tx)
		return;

	TxType = (METER_TX_TYPE)type;
	if(TxType == TX_PWR_SWR_OLD)
		TxType = TX_PWR_SWR;
	SmType = txSmType(TxType);
	(TxType == TX_PWR_SWR ? pTxPwrMeter : TxType == TX_OUT_METER ? pTxOutMeter : pTxMicMeter)->setChecked(true);
}

int SMeterSDR::GetTxType()
{
	return (int)TxType;
}

int SMeterSDR::GetRxType()
{
	return (int)RxType;
}

void SMeterSDR::SetVHF(bool type)
{
	isVHF = type;
}

void SMeterSDR::SetRxType(int type)
{
	if(Tx)
		return;

	RxType = (METER_RX_TYPE)type;

	// receiving: the S-meter, dual (dBm + S), dBm only or S only. (ADC L / R, the levels of the
	// receiver IQ stream from the sound card SDR times, are gone: the ADC overload is the CLIP
	// flag of the device, on the panorama.)
	RxType = (type == RX_DBM_ONLY || type == RX_S_ONLY || (type == RX_FDV && fdvActive)) ? (METER_RX_TYPE)type : RX_SMETER;
	pRxSmeter->setChecked(true);
	SmType = SMETER;
	sSql = getPosFromDbm(SqlVal);           // the scale of the mode
}
void SMeterSDR::GetTxType(QAction * action)
{
	if(action == pTxPwrMeter)
		TxType = TX_PWR_SWR;
	else if(action == pTxOutMeter)
		TxType = TX_OUT_METER;
	else
		TxType = TX_MIC_ALC;
	if(Tx)
		SmType = txSmType(TxType);
}
void SMeterSDR::GetRxType(QAction * action)
{
	int num = pRxActGroup->actions().indexOf(action);
	if((SMETER_TYPE)num == SMETER)
	{
		if(!Tx)
			SmType = SMETER;
		RxType = RX_SMETER;
	}
	else if((SMETER_TYPE)num == ADCL)
	{
		if(!Tx)
			SmType = ADCL;
		RxType = RX_DBM_ONLY;
	}
	else if((SMETER_TYPE)num == ADCR)
	{
		if(!Tx)
			SmType = ADCR;
		RxType = RX_S_ONLY;
	}
}

void SMeterSDR::drawAdcL()
{
	pPainter->begin(this);
		pPainter->setRenderHint(QPainter::TextAntialiasing);
		int w = width();
		int h = height();
		float Len = w - 2*OFFSET;
		float StepL = Len/6;

		pLineGradient->setColorAt(0.0, ColorParam.ColorSmBackTopColor);
		pLineGradient->setColorAt(1.0, ColorParam.ColorSmBackBottColor);
		pLineGradient->setStart(0, 0);
		pLineGradient->setFinalStop(0, h);
		pPainter->setBrush((*pLineGradient));
		pPainter->setPen(Qt::black);
		pPainter->drawRect(0,0, w-1, h-1);
		pPenLines->setColor(ColorParam.ColorSmLinesLow);
		pPenLines->setWidth(2);
		pPainter->setPen((*pPenLines));
		pPainter->setBrush(Qt::NoBrush);
		pPainter->drawLine(OFFSET, 30, w - OFFSET - StepL, 30);
		pPenLines->setColor(ColorParam.ColorSmLinesHigh);
		pPainter->setPen((*pPenLines));
		pPainter->drawLine(w - OFFSET - StepL, 30, w - OFFSET, 30);

		int LevelNum = -100;
		QString strNum;
		pPainter->setFont((*pFontScale));
		QFontMetrics fm((*pFontScale));
		for(float begin = OFFSET; begin <= (w - 0.9*OFFSET); begin += StepL)
		{
			if(begin <= (w - OFFSET - 0.9*StepL))
			{
				pPenLines->setColor(ColorParam.ColorSmLinesLow);
				pPenLines->setWidth(2);
				pPainter->setPen((*pPenLines));
				pPainter->drawLine(begin, 30, begin, 25);
				pPenLines->setWidth(1);
				pPainter->setPen((*pPenLines));
				pPainter->drawLine(begin-StepL*0.5, 30, begin-StepL*0.5, 25);

				pPainter->drawLine(begin-StepL*0.25, 30, begin-StepL*0.25, 27);
				pPainter->drawLine(begin-StepL*0.75, 30, begin-StepL*0.75, 27);
			}
			else
			{
				pPenLines->setWidth(2);
				pPainter->setPen((*pPenLines));
				pPenLines->setColor(ColorParam.ColorSmLinesHigh);
				pPainter->setPen((*pPenLines));
				pPainter->drawLine(begin, 30, begin, 25);
				pPenLines->setWidth(1);
				pPainter->setPen((*pPenLines));
				pPainter->drawLine(begin-StepL*0.5, 30, begin-StepL*0.5, 25);

				pPainter->drawLine(begin-StepL*0.25, 30, begin-StepL*0.25, 27);
				pPainter->drawLine(begin-StepL*0.75, 30, begin-StepL*0.75, 27);
			}
			strNum.setNum(LevelNum);
			int TextW = pFontM->horizontalAdvance(strNum);
			pPenLines->setColor(Qt::black);
			pPainter->setPen((*pPenLines));
			pPainter->drawText(begin - TextW/2.0 + StepL, 24, strNum);
			pPenLines->setColor(ColorParam.ColorSmScaleNum);
			pPainter->setPen((*pPenLines));
			pPainter->drawText(begin - TextW/2.0 -1 + StepL, 23, strNum);
			LevelNum += 20;
		}
		pPainter->setPen(Qt::NoPen);
		int r, g, b, a;
		ColorParam.ColorSmLimitColor.getRgb(&r, &g, &b, &a);
		pPainter->setBrush(QBrush(QColor(r,g,b,150), Qt::SolidPattern));
		pPainter->drawRect(getPosFromAdcl(AdclValMin), 28, getPosFromAdcl(AdclValMax)-getPosFromAdcl(AdclValMin), 5);

		float pos = getPosFromAdcl(AdclValDraw);
		pPenLines->setWidth(1);
		pPenLines->setColor(ColorParam.ColorSmCursorBorderColor);
		pPainter->setPen((*pPenLines));
		pPainter->setBrush(ColorParam.ColorSmCursorColor);
		pPainter->drawRect(pos-1, 10, 3, 23);
		pPainter->drawPixmap(pos+3, 10, 3, 23, (*pImgCursorShadow));

		pPainter->setFont((*pFontMainNum));
		strNum = "ADC L: " + QString::number(AdclValDraw, 'f', 1);
		pPenLines->setColor(Qt::black);
		pPainter->setPen((*pPenLines));
		pPainter->drawText(3, 12, strNum);
		pPenLines->setColor(ColorParam.ColorSmDbmNum);
		pPainter->setPen((*pPenLines));
		pPainter->drawText(2, 11, strNum);
	pPainter->end();
}

void SMeterSDR::drawAdcR()
{
	pPainter->begin(this);
		pPainter->setRenderHint(QPainter::TextAntialiasing);
		int w = width();
		int h = height();
		float Len = w - 2*OFFSET;
		float StepL = Len/6;
		pLineGradient->setColorAt(0.0, ColorParam.ColorSmBackTopColor);
		pLineGradient->setColorAt(1.0, ColorParam.ColorSmBackBottColor);
		pLineGradient->setStart(0, 0);
		pLineGradient->setFinalStop(0, h);
		pPainter->setBrush((*pLineGradient));
		pPainter->setPen(Qt::black);
		pPainter->drawRect(0,0, w-1, h-1);

		pPenLines->setColor(ColorParam.ColorSmLinesLow);
		pPenLines->setWidth(2);
		pPainter->setPen((*pPenLines));
		pPainter->setBrush(Qt::NoBrush);
		pPainter->drawLine(OFFSET, 30, w - OFFSET - StepL, 30);
		pPenLines->setColor(ColorParam.ColorSmLinesHigh);
		pPainter->setPen((*pPenLines));
		pPainter->drawLine(w - OFFSET - StepL, 30, w - OFFSET, 30);
		int LevelNum = -100;
		QString strNum;
		pPainter->setFont((*pFontScale));
		QFontMetrics fm((*pFontScale));
		for(float begin = OFFSET; begin <= (w - 0.9*OFFSET); begin += StepL)
		{
			if(begin <= (w - OFFSET - 0.9*StepL))
			{
				pPenLines->setColor(ColorParam.ColorSmLinesLow);
				pPenLines->setWidth(2);
				pPainter->setPen((*pPenLines));
				pPainter->drawLine(begin, 30, begin, 25);
				pPenLines->setWidth(1);
				pPainter->setPen((*pPenLines));
				pPainter->drawLine(begin-StepL*0.5, 30, begin-StepL*0.5, 25);

				pPainter->drawLine(begin-StepL*0.25, 30, begin-StepL*0.25, 27);
				pPainter->drawLine(begin-StepL*0.75, 30, begin-StepL*0.75, 27);
			}
			else
			{
				pPenLines->setWidth(2);
				pPainter->setPen((*pPenLines));
				pPenLines->setColor(ColorParam.ColorSmLinesHigh);
				pPainter->setPen((*pPenLines));
				pPainter->drawLine(begin, 30, begin, 25);
				pPenLines->setWidth(1);
				pPainter->setPen((*pPenLines));
				pPainter->drawLine(begin-StepL*0.5, 30, begin-StepL*0.5, 25);

				pPainter->drawLine(begin-StepL*0.25, 30, begin-StepL*0.25, 27);
				pPainter->drawLine(begin-StepL*0.75, 30, begin-StepL*0.75, 27);
			}
			strNum.setNum(LevelNum);
			int TextW = pFontM->horizontalAdvance(strNum);
			pPenLines->setColor(Qt::black);
			pPainter->setPen((*pPenLines));
			pPainter->drawText(begin - TextW/2.0 + StepL, 24, strNum);
			pPenLines->setColor(ColorParam.ColorSmScaleNum);
			pPainter->setPen((*pPenLines));
			pPainter->drawText(begin - TextW/2.0 -1 + StepL, 23, strNum);
			LevelNum += 20;
		}
		pPainter->setPen(Qt::NoPen);
		int r, g, b, a;
		ColorParam.ColorSmLimitColor.getRgb(&r, &g, &b, &a);
		pPainter->setBrush(QBrush(QColor(r,g,b,150), Qt::SolidPattern));
		pPainter->drawRect(getPosFromAdcr(AdcrValMin), 28, getPosFromAdcr(AdcrValMax)-getPosFromAdcr(AdcrValMin), 5);
		float pos = getPosFromAdcr(AdcrValDraw);
		pPenLines->setWidth(1);
		pPenLines->setColor(ColorParam.ColorSmCursorBorderColor);
		pPainter->setPen((*pPenLines));
		pPainter->setBrush(ColorParam.ColorSmCursorColor);
		pPainter->drawRect(pos-1, 10, 3, 23);
		pPainter->drawPixmap(pos+3, 10, 3, 23, (*pImgCursorShadow));
		pPainter->setFont((*pFontMainNum));
		strNum = "ADC R: " + QString::number(AdcrValDraw, 'f', 1);
		pPenLines->setColor(Qt::black);
		pPainter->setPen((*pPenLines));
		pPainter->drawText(3, 12, strNum);
		pPenLines->setColor(ColorParam.ColorSmDbmNum);
		pPainter->setPen((*pPenLines));
		pPainter->drawText(2, 11, strNum);
	pPainter->end();
}

void SMeterSDR::drawMic()
{
	pPainter->begin(this);
		pPainter->setRenderHint(QPainter::TextAntialiasing);
		int w = width();
		int h = height();
		float Len = w - 2*OFFSET;
		float StepL = Len/4;
		pLineGradient->setColorAt(0.0, ColorParam.ColorSmBackTopColor);
		pLineGradient->setColorAt(1.0, ColorParam.ColorSmBackBottColor);
		pLineGradient->setStart(0, 0);
		pLineGradient->setFinalStop(0, h);
		pPainter->setBrush((*pLineGradient));
		pPainter->setPen(Qt::black);
		pPainter->drawRect(0,0, w-1, h-1);
		pPenLines->setColor(ColorParam.ColorSmLinesLow);
		pPenLines->setWidth(2);
		pPainter->setPen((*pPenLines));
		pPainter->setBrush(Qt::NoBrush);
		pPainter->drawLine(OFFSET, 30, w - OFFSET - StepL, 30);
		pPenLines->setColor(ColorParam.ColorSmLinesHigh);
		pPainter->setPen((*pPenLines));
		pPainter->drawLine(w - OFFSET - StepL, 30, w - OFFSET, 30);
		int LevelNum = -20;
		QString strNum;
		pPainter->setFont((*pFontScale));
		QFontMetrics fm((*pFontScale));
		for(float begin = OFFSET; begin <= (w - 0.9*OFFSET); begin += StepL)
		{
			if(begin <= (w - OFFSET - 0.9*StepL))
			{
				pPenLines->setColor(ColorParam.ColorSmLinesLow);
				pPenLines->setWidth(2);
				pPainter->setPen((*pPenLines));
				pPainter->drawLine(begin, 30, begin, 25);
				pPenLines->setWidth(1);
				pPainter->setPen((*pPenLines));
				pPainter->drawLine(begin-StepL*0.5, 30, begin-StepL*0.5, 25);
				pPainter->drawLine(begin-StepL*0.25, 30, begin-StepL*0.25, 27);
				pPainter->drawLine(begin-StepL*0.75, 30, begin-StepL*0.75, 27);

				if(begin == OFFSET)
					continue;

				strNum.setNum(LevelNum);
				int TextW = pFontM->horizontalAdvance(strNum);
				pPenLines->setColor(Qt::black);
				pPainter->setPen((*pPenLines));
				pPainter->drawText(begin - TextW/2.0, 24, strNum);
				pPenLines->setColor(ColorParam.ColorSmScaleNum);
				pPainter->setPen((*pPenLines));
				pPainter->drawText(begin - TextW/2.0 -1, 23, strNum);
				LevelNum += 10;
			}
			else
			{
				pPenLines->setColor(ColorParam.ColorSmLinesHigh);
				pPainter->setPen((*pPenLines));
				float tmp = w - OFFSET - StepL;
				pPenLines->setWidth(2);
				pPainter->setPen((*pPenLines));
				pPainter->drawLine(tmp + (1.0f/3.0f)*StepL, 30, tmp + (1.0f/3.0f)*StepL, 25);
				pPainter->drawLine(tmp + (2.0f/3.0f)*StepL, 30, tmp + (2.0f/3.0f)*StepL, 25);
				pPainter->drawLine(tmp + StepL, 30, tmp + StepL, 25);
				pPenLines->setWidth(1);
				pPainter->setPen((*pPenLines));
				pPainter->drawLine(tmp + (1.0f/3.0f)*StepL - (1.0f/6.0f)*StepL, 30, tmp + (1.0f/3.0f)*StepL - (1.0f/6.0f)*StepL, 27);
				pPainter->drawLine(tmp + (2.0f/3.0f)*StepL - (1.0f/6.0f)*StepL, 30, tmp + (2.0f/3.0f)*StepL - (1.0f/6.0f)*StepL, 27);
				pPainter->drawLine(tmp + StepL - (1.0f/6.0f)*StepL, 30, tmp + StepL - (1.0f/6.0f)*StepL, 27);
				pPenLines->setColor(Qt::black);
				pPainter->setPen((*pPenLines));
				strNum.setNum(1);
				int TextW = pFontM->horizontalAdvance(strNum);
				pPainter->drawText(tmp + (1.0f/3.0f)*StepL - TextW/2.0+1, 24, strNum);
				strNum.setNum(2);
				TextW = pFontM->horizontalAdvance(strNum);
				pPainter->drawText(tmp + (2.0f/3.0f)*StepL - TextW/2.0+1, 24, strNum);
				strNum.setNum(3);
				TextW = pFontM->horizontalAdvance(strNum);
				pPainter->drawText(tmp + StepL - TextW/2.0+1, 24, strNum);

				pPenLines->setColor(ColorParam.ColorSmScaleNum);
				pPainter->setPen((*pPenLines));
				strNum.setNum(1);
				TextW = pFontM->horizontalAdvance(strNum);
				pPainter->drawText(tmp + (1.0f/3.0f)*StepL - TextW/2.0, 23, strNum);
				strNum.setNum(2);
				TextW = pFontM->horizontalAdvance(strNum);
				pPainter->drawText(tmp + (2.0f/3.0f)*StepL - TextW/2.0, 23, strNum);
				strNum.setNum(3);
				TextW = pFontM->horizontalAdvance(strNum);
				pPainter->drawText(tmp + StepL - TextW/2.0, 23, strNum);

				break;
			}
		}
		pPainter->setPen(Qt::NoPen);
		int r, g, b, a;
		ColorParam.ColorSmLimitColor.getRgb(&r, &g, &b, &a);
		pPainter->setBrush(QBrush(QColor(r,g,b,150), Qt::SolidPattern));
		pPainter->drawRect(getPosFromMic(MicValMin), 28, getPosFromMic(MicValMax)-getPosFromMic(MicValMin), 5);
		float pos = getPosFromMic(MicValDraw);
		pPenLines->setWidth(1);
		pPenLines->setColor(ColorParam.ColorSmCursorBorderColor);
		pPainter->setPen((*pPenLines));
		pPainter->setBrush(ColorParam.ColorSmCursorColor);
		pPainter->drawRect(pos-1, 10, 3, 23);
		pPainter->drawPixmap(pos+3, 10, 3, 23, (*pImgCursorShadow));
		pPainter->setFont((*pFontMainNum));
		strNum = "Mic: " + QString::number(MicValDraw, 'f', 1) + "dB";
		pPenLines->setColor(Qt::black);
		pPainter->setPen((*pPenLines));
		pPainter->drawText(3, 12, strNum);
		pPenLines->setColor(ColorParam.ColorSmDbmNum);
		pPainter->setPen((*pPenLines));
		pPainter->drawText(2, 11, strNum);
		drawAlcText(w);
	pPainter->end();
}

// "ALC -x.x dB" in the right top corner (the painter is active); red while the ALC reduces
// by 3 dB or more
void SMeterSDR::drawAlcText(float w)
{
	QString str = "ALC " + QString::number(chAlc.draw, 'f', 1) + "dB";
	int tw = QFontMetrics(*pFontMainNum).horizontalAdvance(str);
	pPenLines->setColor(Qt::black);
	pPainter->setPen((*pPenLines));
	pPainter->drawText(w - tw - 3, 12, str);
	pPenLines->setColor(chAlc.draw <= -3.0f ? ColorParam.ColorSmLinesHigh : ColorParam.ColorSmDbmNum);
	pPainter->setPen((*pPenLines));
	pPainter->drawText(w - tw - 4, 11, str);
}

// ALC scale: the gain reduction 0 .. 20 dB from the left; 0 .. 15 dB green, 15 .. 20 dB red
float SMeterSDR::getPosFromAlc(float gainDb)
{
	float Len = width() - 2*OFFSET;
	float r = -gainDb;
	if(r < 0)
		r = 0;
	if(r > 20)
		r = 20;
	return OFFSET + Len*(r/20.0f);
}

// ---- the two-scale TX meters ----------------------------------------------------------------

// Mic: -40 .. 0 dBFS (the peak at the TX DSP input), red from -3 dB
float SMeterSDR::getPosFromMicLevel(float dBfs)
{
	float Len = width() - 2*OFFSET;
	float v = qBound(-40.0f, dBfs, 0.0f);
	return OFFSET + Len*((v + 40.0f)/40.0f);
}

// Power: 0 .. pwrFullScale W
float SMeterSDR::getPosFromPwr(float w)
{
	float Len = width() - 2*OFFSET;
	return OFFSET + Len*qBound(0.0f, w/pwrFullScale, 1.0f);
}

// SWR: by the reflection coefficient (s - 1)/(s + 1), 1.0 at the left, 9.9 at the right
// (1.5 / 2 / 3 / 5 spread as on an analogue SWR meter)
float SMeterSDR::getPosFromSwrDual(float swr)
{
	float Len = width() - 2*OFFSET;
	float s = qBound(1.0f, swr, 9.9f);
	float g = (s - 1.0f)/(s + 1.0f);
	return OFFSET + Len*(g/0.816f);
}

void SMeterSDR::drawDual(const DualScale &top, float (SMeterSDR::*posTop)(float), const DualCh &a, const QString &textA,
                         const DualScale &bot, float (SMeterSDR::*posBot)(float), const DualCh &b, const QString &textB,
                         bool peakHighA, bool peakHighB)
{
	pPainter->begin(this);
		pPainter->setRenderHint(QPainter::TextAntialiasing);
		const int w = width();
		const int h = height();
		pLineGradient->setColorAt(0.0, ColorParam.ColorSmBackTopColor);
		pLineGradient->setColorAt(1.0, ColorParam.ColorSmBackBottColor);
		pLineGradient->setStart(0, 0);
		pLineGradient->setFinalStop(0, h);
		pPainter->setBrush((*pLineGradient));
		pPainter->setPen(Qt::black);
		pPainter->drawRect(0, 0, w-1, h-1);
		QFontMetrics fmMain((*pFontMainNum));
		// the numbers on the left: the scale labels stay clear of them
		const int clearA = fmMain.horizontalAdvance(textA) + 6;
		const int clearB = fmMain.horizontalAdvance(textB) + 6;

		auto scale = [&](const DualScale &sc, float (SMeterSDR::*pos)(float), bool upper) {
			const int yLine = upper ? 17 : 19;
			const int yTick = upper ? 13 : 23;
			const int yHalf = upper ? 15 : 21;
			const int yText = upper ? 10 : 34;
			const int clear = upper ? clearA : clearB;
			// the scale line, its red part over it
			const float x0 = OFFSET, x1 = w - OFFSET;
			const float lo = qMin(sc.redFrom, sc.redTo), hi = qMax(sc.redFrom, sc.redTo);
			pPenLines->setWidth(1);
			pPenLines->setColor(ColorParam.ColorSmLinesLow);
			pPainter->setPen((*pPenLines));
			pPainter->drawLine(x0, yLine, x1, yLine);
			if(hi > lo)
			{
				pPenLines->setColor(ColorParam.ColorSmLinesHigh);
				pPainter->setPen((*pPenLines));
				pPainter->drawLine((this->*pos)(sc.redFrom), yLine, (this->*pos)(sc.redTo), yLine);
			}
			pPainter->setFont((*pFontScale));
			for(int k = 0; k < sc.ticks.size(); k++)
			{
				const float x = (this->*pos)(sc.ticks[k]);
				const bool red = (hi > lo) && sc.ticks[k] >= lo && sc.ticks[k] <= hi;
				pPenLines->setColor(red ? ColorParam.ColorSmLinesHigh : ColorParam.ColorSmLinesLow);
				pPenLines->setWidth(2);
				pPainter->setPen((*pPenLines));
				pPainter->drawLine(x, yLine, x, yTick);
				if(k > 0)
				{
					// a half tick between the long ones
					const float xm = 0.5f*(x + (this->*pos)(sc.ticks[k-1]));
					pPenLines->setWidth(1);
					pPainter->setPen((*pPenLines));
					pPainter->drawLine(xm, yLine, xm, yHalf);
				}
				const QString &l = sc.labels[k];
				const int tw = pFontM->horizontalAdvance(l);
				float xt = x - tw/2.0f;
				if(xt + tw > w - 2)
					xt = w - 2 - tw;
				if(xt < clear)
					continue;
				pPenLines->setColor(Qt::black);
				pPainter->setPen((*pPenLines));
				pPainter->drawText(xt + 1, yText + 1, l);
				pPenLines->setColor(ColorParam.ColorSmScaleNum);
				pPainter->setPen((*pPenLines));
				pPainter->drawText(xt, yText, l);
			}
		};
		scale(top, posTop, true);
		scale(bot, posBot, false);

		// limit bars (the peak lately) and the pointers: the top one above the line, the
		// bottom one below it
		int r, g, bl, al;
		ColorParam.ColorSmLimitColor.getRgb(&r, &g, &bl, &al);
		pPainter->setPen(Qt::NoPen);
		pPainter->setBrush(QBrush(QColor(r, g, bl, 150), Qt::SolidPattern));
		auto bar = [&](float xa, float xb, int y, int hh) {
			if(xb < xa)
				std::swap(xa, xb);
			pPainter->drawRect(QRectF(xa, y, xb - xa, hh));
		};
		bar((this->*posTop)(a.draw), (this->*posTop)(a.peak), 14, 3);
		bar((this->*posBot)(b.draw), (this->*posBot)(b.peak), 20, 3);
		Q_UNUSED(peakHighA);
		Q_UNUSED(peakHighB);
		pPenLines->setWidth(1);
		pPenLines->setColor(ColorParam.ColorSmCursorBorderColor);
		pPainter->setPen((*pPenLines));
		pPainter->setBrush(ColorParam.ColorSmCursorColor);
		const float pa = (this->*posTop)(a.draw);
		const float pb = (this->*posBot)(b.draw);
		pPainter->drawRect(QRectF(pa - 1, 3, 3, 14));
		pPainter->drawPixmap(qRound(pa) + 3, 3, 3, 14, (*pImgCursorShadow));
		pPainter->drawRect(QRectF(pb - 1, 19, 3, 14));
		pPainter->drawPixmap(qRound(pb) + 3, 19, 3, 14, (*pImgCursorShadow));

		// the numbers: the top value at the top left, the bottom one at the bottom left
		pPainter->setFont((*pFontMainNum));
		pPenLines->setColor(Qt::black);
		pPainter->setPen((*pPenLines));
		pPainter->drawText(3, 12, textA);
		pPainter->drawText(3, 35, textB);
		pPenLines->setColor(ColorParam.ColorSmDbmNum);
		pPainter->setPen((*pPenLines));
		pPainter->drawText(2, 11, textA);
		pPainter->drawText(2, 34, textB);
	pPainter->end();
}

void SMeterSDR::drawMicAlc()
{
	static DualScale top, bot;
	if(top.ticks.isEmpty())
	{
		top.ticks = { -40, -30, -20, -10, -3, 0 };
		top.labels = QStringList{ "-40", "-30", "-20", "-10", "-3", "0" };
		top.redFrom = -3;
		top.redTo = 0;
		bot.ticks = { 0, -5, -10, -15, -20 };
		bot.labels = QStringList{ "0", "-5", "-10", "-15", "-20" };
		bot.redFrom = -10;
		bot.redTo = -20;
	}
	QString ta = "Mic " + (chMic.draw <= -59.5f ? QString("--") : QString::number(chMic.draw, 'f', 1)) + "dB";
	QString tb = "ALC " + QString::number(chAlc.draw, 'f', 1) + "dB";
	drawDual(top, &SMeterSDR::getPosFromMicLevel, chMic, ta, bot, &SMeterSDR::getPosFromAlc, chAlc, tb, true, false);
}

// IQ: -120 .. 0 dBFS, red from -6 dB (near the full scale of the receiver samples)
float SMeterSDR::getPosFromIq(float dBfs)
{
	float Len = width() - 2*OFFSET;
	return OFFSET + Len*((qBound(-120.0f, dBfs, 0.0f) + 120.0f)/120.0f);
}

void SMeterSDR::drawIq()
{
	static DualScale sc;
	if(sc.ticks.isEmpty())
	{
		sc.ticks = { -120, -100, -80, -60, -40, -20, 0 };
		sc.labels = QStringList{ "-120", "-100", "-80", "-60", "-40", "-20", "0" };
		sc.redFrom = -6;
		sc.redTo = 0;
	}
	QString ta = "I " + QString::number(chI.draw, 'f', 1) + "dB";
	QString tb = "Q " + QString::number(chQ.draw, 'f', 1) + "dB";
	drawDual(sc, &SMeterSDR::getPosFromIq, chI, ta, sc, &SMeterSDR::getPosFromIq, chQ, tb, true, true);
}

void SMeterSDR::drawPwrSwr()
{
	DualScale top;
	for(int k = 0; k <= 5; k++)
	{
		float v = pwrFullScale*k/5.0f;
		top.ticks.append(v);
		top.labels.append(QString::number(v, 'g', 3));
	}
	top.redFrom = top.redTo = 0;            // no red part
	static DualScale bot;
	if(bot.ticks.isEmpty())
	{
		bot.ticks = { 1.0f, 1.5f, 2.0f, 3.0f, 5.0f, 9.9f };
		bot.labels = QStringList{ "1", "1.5", "2", "3", "5", "10" };
		bot.redFrom = 3.0f;
		bot.redTo = 9.9f;
	}
	QString ta = "PWR " + QString::number(chPwr.draw, 'f', chPwr.draw < 10.0f ? 1 : 0) + "W";
	QString tb = "SWR " + QString::number(chSwr.draw, 'f', 1);
	drawDual(top, &SMeterSDR::getPosFromPwr, chPwr, ta, bot, &SMeterSDR::getPosFromSwrDual, chSwr, tb, true, true);
}

void SMeterSDR::drawPower()
{
	pPainter->begin(this);
		pPainter->setRenderHint(QPainter::TextAntialiasing);
		int w = width();
		int h = height();
		float Len = w - 2*OFFSET;
		float StepL = Len/5;
		pLineGradient->setColorAt(0.0, ColorParam.ColorSmBackTopColor);
		pLineGradient->setColorAt(1.0, ColorParam.ColorSmBackBottColor);
		pLineGradient->setStart(0, 0);
		pLineGradient->setFinalStop(0, h);
		pPainter->setBrush((*pLineGradient));
		pPainter->setPen(Qt::black);
		pPainter->drawRect(0,0, w-1, h-1);
		pPenLines->setColor(ColorParam.ColorSmLinesLow);
		pPenLines->setWidth(2);
		pPainter->setPen((*pPenLines));
		pPainter->setBrush(Qt::NoBrush);
		pPainter->drawLine(OFFSET, 30, w - OFFSET - StepL, 30);
		pPenLines->setColor(ColorParam.ColorSmLinesHigh);
		pPainter->setPen((*pPenLines));
		pPainter->drawLine(w - OFFSET - StepL, 30, w - OFFSET, 30);
		int LevelNum = 10;
		QString strNum;
		pPainter->setFont((*pFontScale));
		QFontMetrics fm((*pFontScale));
		for(float begin = OFFSET; begin <= (w - 0.9*OFFSET); begin += StepL)
		{
			if(begin <= (w - OFFSET - 0.9*StepL))
			{
				pPenLines->setColor(ColorParam.ColorSmLinesLow);
				pPenLines->setWidth(2);
				pPainter->setPen((*pPenLines));
				pPainter->drawLine(begin, 30, begin, 25);
				pPenLines->setWidth(1);
				pPainter->setPen((*pPenLines));
				pPainter->drawLine(begin-StepL*0.5, 30, begin-StepL*0.5, 25);
				pPainter->drawLine(begin-StepL*0.25, 30, begin-StepL*0.25, 27);
				pPainter->drawLine(begin-StepL*0.75, 30, begin-StepL*0.75, 27);
			}
			else
			{
				pPenLines->setColor(ColorParam.ColorSmLinesHigh);
				pPainter->setPen((*pPenLines));
				pPainter->drawLine(begin, 30, begin, 26);
				pPenLines->setWidth(1);
				pPainter->setPen((*pPenLines));
				pPainter->drawLine(begin-StepL*0.5, 30, begin-StepL*0.5, 25);
				pPainter->drawLine(begin-StepL*0.25, 30, begin-StepL*0.25, 27);
				pPainter->drawLine(begin-StepL*0.75, 30, begin-StepL*0.75, 27);
			}
			strNum.setNum(LevelNum);
			int TextW = pFontM->horizontalAdvance(strNum);
			pPenLines->setColor(Qt::black);
			pPainter->setPen((*pPenLines));
			pPainter->drawText(begin - TextW/2.0 + StepL, 24, strNum);
			pPenLines->setColor(ColorParam.ColorSmScaleNum);
			pPainter->setPen((*pPenLines));
			pPainter->drawText(begin - TextW/2.0 -1 + StepL, 23, strNum);
			LevelNum += 10;
		}
		float pos = getPosFromPower(PowerVal);
		pPenLines->setWidth(1);
		pPenLines->setColor(ColorParam.ColorSmCursorBorderColor);
		pPainter->setPen((*pPenLines));
		pPainter->setBrush(ColorParam.ColorSmCursorColor);
		pPainter->drawRect(pos-1, 10, 3, 23);
		pPainter->drawPixmap(pos+3, 10, 3, 23, (*pImgCursorShadow));
		pPainter->setFont((*pFontMainNum));
		strNum = "Power: " + QString::number(PowerVal, 'f', 1) + "W";
		pPenLines->setColor(Qt::black);
		pPainter->setPen((*pPenLines));
		pPainter->drawText(3, 12, strNum);
		pPenLines->setColor(ColorParam.ColorSmDbmNum);
		pPainter->setPen((*pPenLines));
		pPainter->drawText(2, 11, strNum);
	pPainter->end();
}

void SMeterSDR::drawSWR()
{
	pPainter->begin(this);
		pPainter->setRenderHint(QPainter::TextAntialiasing);
		int w = width();
		int h = height();
		float Len = w - 2*OFFSET;
		float StepL = Len/4;
		pLineGradient->setColorAt(0.0, ColorParam.ColorSmBackTopColor);
		pLineGradient->setColorAt(1.0, ColorParam.ColorSmBackBottColor);
		pLineGradient->setStart(0, 0);
		pLineGradient->setFinalStop(0, h);
		pPainter->setBrush((*pLineGradient));
		pPainter->setPen(Qt::black);
		pPainter->drawRect(0,0, w-1, h-1);
		pPenLines->setColor(ColorParam.ColorSmLinesLow);
		pPenLines->setWidth(2);
		pPainter->setPen((*pPenLines));
		pPainter->setBrush(Qt::NoBrush);
		pPainter->drawLine(OFFSET, 30, w - OFFSET - Len/2.0, 30);
		pPenLines->setColor(ColorParam.ColorSmLinesHigh);
		pPainter->setPen((*pPenLines));
		pPainter->drawLine(w - OFFSET - Len/2.0, 30, w - OFFSET, 30);
		int LevelNum = 2;
		QString strNum;
		pPainter->setFont((*pFontScale));
		QFontMetrics fm((*pFontScale));
		for(float begin = OFFSET; begin <= (w - 0.9*OFFSET); begin += StepL)
		{
			if(begin <= (w - OFFSET - Len/2.1))
			{
				pPenLines->setColor(ColorParam.ColorSmLinesLow);
				pPenLines->setWidth(2);
				pPainter->setPen((*pPenLines));
				pPainter->drawLine(begin, 30, begin, 25);
				pPenLines->setWidth(1);
				pPainter->setPen((*pPenLines));
				pPainter->drawLine(begin-StepL*0.5, 30, begin-StepL*0.5, 25);
				pPainter->drawLine(begin-StepL*0.25, 30, begin-StepL*0.25, 27);
				pPainter->drawLine(begin-StepL*0.75, 30, begin-StepL*0.75, 27);

				if(begin == OFFSET)
					continue;

				strNum.setNum(LevelNum);
				int TextW = pFontM->horizontalAdvance(strNum);
				pPenLines->setColor(Qt::black);
				pPainter->setPen((*pPenLines));
				pPainter->drawText(begin - TextW/2.0+1, 24, strNum);
				pPenLines->setColor(ColorParam.ColorSmScaleNum);
				pPainter->setPen((*pPenLines));
				pPainter->drawText(begin - TextW/2.0, 23, strNum);
				LevelNum += 1;
			}
			else
			{
				pPenLines->setColor(ColorParam.ColorSmLinesHigh);
				pPainter->setPen((*pPenLines));
				pPainter->drawLine(getPosFromSWR(5), 30, getPosFromSWR(5), 26);
				pPainter->drawLine(getPosFromSWR(10), 30, getPosFromSWR(10), 26);
				pPenLines->setColor(Qt::black);
				pPainter->setPen((*pPenLines));
				strNum.setNum(5);
				int TextW = pFontM->horizontalAdvance(strNum);
				pPainter->drawText(getPosFromSWR(5) - TextW/2.0+1, 24, strNum);
				strNum.setNum(10);
				TextW = pFontM->horizontalAdvance(strNum);
				pPainter->drawText(getPosFromSWR(10) - TextW/2.0+1, 24, strNum);
				pPenLines->setColor(ColorParam.ColorSmScaleNum);
				pPainter->setPen((*pPenLines));
				strNum.setNum(5);
				TextW = pFontM->horizontalAdvance(strNum);
				pPainter->drawText(getPosFromSWR(5) - TextW/2.0, 23, strNum);
				strNum.setNum(10);
				TextW = pFontM->horizontalAdvance(strNum);
				pPainter->drawText(getPosFromSWR(10) - TextW/2.0, 23, strNum);
				break;
			}
		}
		float pos = getPosFromSWR(SWRVal);
		pPenLines->setWidth(1);
		pPenLines->setColor(ColorParam.ColorSmCursorBorderColor);
		pPainter->setPen((*pPenLines));
		pPainter->setBrush(ColorParam.ColorSmCursorColor);
		pPainter->drawRect(pos-1, 10, 3, 23);
		pPainter->drawPixmap(pos+3, 10, 3, 23, (*pImgCursorShadow));
		pPainter->setFont((*pFontMainNum));
		strNum = "SWR: " + QString::number(SWRVal, 'f', 1);
		pPenLines->setColor(Qt::black);
		pPainter->setPen((*pPenLines));
		pPainter->drawText(3, 12, strNum);
		pPenLines->setColor(ColorParam.ColorSmDbmNum);
		pPainter->setPen((*pPenLines));
		pPainter->drawText(2, 11, strNum);
	pPainter->end();
}

void SMeterSDR::saveSettings(QSettings *pSettings)
{
	SM_PARAM tmp = pSmOpt->getSettingsParam();
	pSettings->beginGroup("SmeterGui");
		pSettings->setValue("ColorSmBackBottColor", tmp.ColorSmBackBottColor);
		pSettings->setValue("ColorSmBackTopColor", tmp.ColorSmBackTopColor);
		pSettings->setValue("ColorSmCursorBorderColor", tmp.ColorSmCursorBorderColor);
		pSettings->setValue("ColorSmCursorColor", tmp.ColorSmCursorColor);
		pSettings->setValue("ColorSmDbmNum",  tmp.ColorSmDbmNum);
		pSettings->setValue("ColorSmLimitColor",  tmp.ColorSmLimitColor);
		pSettings->setValue("ColorSmLinesHigh", tmp.ColorSmLinesHigh);
		pSettings->setValue("ColorSmLinesLow", tmp.ColorSmLinesLow);
		pSettings->setValue("ColorSmSQLBorderColor", tmp.ColorSmSQLBorderColor);
		pSettings->setValue("ColorSmSQLCursorColor", tmp.ColorSmSQLCursorColor);
		pSettings->setValue("ColorSmScaleNum", tmp.ColorSmScaleNum);
		pSettings->setValue("ColorSmStyle", tmp.Style);
		pSettings->setValue("OceanStyleSet", true);
		pSettings->setValue("RxType", RxType == RX_FDV ? (int)rxTypeBeforeFdv : GetRxType());
		pSettings->setValue("TxType", GetTxType());
	pSettings->endGroup();
}
void SMeterSDR::restoreSettings(QSettings *pSettings)
{
	SM_PARAM tmp;
	pSettings->beginGroup("SmeterGui");
        tmp.ColorSmBackBottColor = pSettings->value("ColorSmBackBottColor", QColor(0, 0, 0)).value<QColor>();
        tmp.ColorSmBackTopColor = pSettings->value("ColorSmBackTopColor", QColor(0, 0, 0)).value<QColor>();
        tmp.ColorSmCursorBorderColor = pSettings->value("ColorSmCursorBorderColor", QColor(Qt::black)).value<QColor>();
        tmp.ColorSmCursorColor = pSettings->value("ColorSmCursorColor", QColor(Qt::white)).value<QColor>();
        tmp.ColorSmDbmNum = pSettings->value("ColorSmDbmNum", QColor(Qt::yellow)).value<QColor>();
		tmp.ColorSmLimitColor = pSettings->value("ColorSmLimitColor", QColor(255, 255, 255, 150)).value<QColor>();
        tmp.ColorSmLinesHigh = pSettings->value("ColorSmLinesHigh", QColor(255, 0, 0)).value<QColor>();
        tmp.ColorSmLinesLow = pSettings->value("ColorSmLinesLow", QColor(Qt::green)).value<QColor>();
        tmp.ColorSmSQLBorderColor = pSettings->value("ColorSmSQLBorderColor", QColor(Qt::black)).value<QColor>();
        tmp.ColorSmSQLCursorColor = pSettings->value("ColorSmSQLCursorColor", QColor(Qt::yellow)).value<QColor>();
        tmp.ColorSmScaleNum = pSettings->value("ColorSmScaleNum", QColor(Qt::white)).value<QColor>();
        tmp.Style = pSettings->value("ColorSmStyle", (int)USER).toInt();
        // v297: the Deep Ocean style once, instead of the black field; the colours of User are
        // kept (Style: User in the S-meter options brings them back)
        if(!pSettings->value("OceanStyleSet", false).toBool())
        {
            tmp.Style = (int)OCEAN;
            pSettings->setValue("OceanStyleSet", true);
        }
        SetRxType(pSettings->value("RxType", 0).toInt());
        SetTxType(pSettings->value("TxType", 0).toInt());

        TxType = (METER_TX_TYPE)qBound(0, pSettings->value("TxType", 0).toInt(), 3);
        if(TxType == TX_PWR_SWR_OLD)
            TxType = TX_PWR_SWR;
        (TxType == TX_PWR_SWR ? pTxPwrMeter : TxType == TX_OUT_METER ? pTxOutMeter : pTxMicMeter)->setChecked(true);

    pSettings->endGroup();
    pSmOpt->setSettingsParam(tmp);
}
