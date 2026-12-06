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

#ifndef SMETERSDR_H
#define SMETERSDR_H

#include <QtGui>
#include <QWidget>
#include "SMeterOptions.h"

#define OFFSET 5
#define DBM_BUF_SIZE 255

class QAction;
class QActionGroup;
class QMenu;

class SMeterSDR : public QWidget
{
    Q_OBJECT

    typedef enum
    {
    	SMETER = 0,
    	ADCL,
    	ADCR,
    	MIC_METER,
    	PWR_METER,
    	SWR_METER,
    	DUAL_MIC_ALC,               // TX: microphone level (top) + ALC (bottom)
    	DUAL_PWR_SWR,               // TX: output power (top) + SWR (bottom)
    	DUAL_IQ                     // RX: the receiver IQ input peak, I (top) + Q (bottom)
    }SMETER_TYPE;

    typedef enum
    {
    	RX_SMETER = 0,              // dBm (above) and S (below)
    	RX_DBM_ONLY,                // one scale: dBm
    	RX_S_ONLY,                  // one scale: S units
    	RX_FDV                      // FreeDV: SNR (above) and sync / callsign (below)
    }METER_RX_TYPE;
    // FreeDV (mode FDV): its meter is in the circle of the left click; on when FDV comes on
    bool fdvActive;
    METER_RX_TYPE rxTypeBeforeFdv;
    int fdvSync;
    QString fdvMode, fdvCall;

    typedef enum
    {
    	TX_MIC_ALC = 0,             // the saved numbers: 0 (the old Mic) -> Mic / ALC,
    	TX_PWR_SWR = 1,             // 1 and 2 (the old Power and SWR) -> Power / SWR,
    	TX_PWR_SWR_OLD = 2,
    	TX_OUT_METER = 3            // 3: the TX output level (the old Mic-meter) + ALC text
    }METER_TX_TYPE;
    SMETER_TYPE txSmType(METER_TX_TYPE t) const;

    // one value of a two-scale TX meter: the value, its drawn value (smoothed) and the
    // peak of the drawn value over the last ~1.3 s (the limit bar)
    struct DualCh
    {
        float val, draw, peak;
        float buf[DBM_BUF_SIZE + 1];
        int idx;
        void init(float v) { val = draw = peak = v; idx = 0; for(int i = 0; i <= DBM_BUF_SIZE; i++) buf[i] = v; }
        // up: at once; down: by 'fall' per 5 ms tick; peakHigh: the peak is the highest value
        // (false: the lowest, for the ALC gain)
        void tick(float fall, bool peakHigh);
    };
    DualCh chMic, chAlc, chPwr, chSwr, chI, chQ, chSnr;
    float pwrFullScale;             // W: 5, 10, 20, 50 or 100, grows with the power seen

    SMeterOptions *pSmOpt;

    QPainter *pPainter;
    QFont *pFontScale;
    QFont *pFontMainNum;
    QFontMetrics *pFontM;
    QPen *pPenLines;
    QPixmap *pImgBackground;
    QPixmap *pImgCursor;
    QPixmap *pImgCursorShadow;
    QPixmap *pImgSql;
    QLinearGradient *pLineGradient;

    float StepdBm;
    float StepS;
    float StepLevel;

    float dBmVal;
    float dBmValMin;
    float dBmValMax;
    float dBmValDraw;
    float *pBuffDbm;
    int dBmLimitsCnt;
    QTimer timerGenVal;
    QTimer timerChangeDbmVal;

    float AdcrVal;
    float AdcrValMin;
    float AdcrValMax;
    float AdcrValDraw;
    float *pBuffAdcr;
    int AdcrLimitsCnt;

    float AdclVal;
    float AdclValMin;
    float AdclValMax;
    float AdclValDraw;
    float *pBuffAdcl;
    int AdclLimitsCnt;

    float MicVal;
    float MicValMin;
    float MicValMax;
    float MicValDraw;
    float *pBuffMic;
    int MicLimitsCnt;

    float PowerVal;
    float PowerValMin;
    float PowerValMax;
    float PowerValDraw;
    float *pBuffPower;
    int PowerLimitsCnt;

    float SWRVal;
    float SWRValMin;
    float SWRValMax;
    float SWRValDraw;
    float *pBuffSWR;
    int SWRLimitsCnt;

    bool SqlOn;
    float SqlVal;
    float sSql, dSql;
    SM_PARAM ColorParam;

    QMenu *pMenuRx;
    QMenu *pMenuTx;
    QAction *pRx;
    QAction *pTx;

    QActionGroup *pRxActGroup;
    QAction *pRxSmeter;
    QAction *pRxAdclMeter;
    QAction *pRxAdcrMeter;

    QActionGroup *pTxActGroup;
    QAction *pTxMicMeter;           // Mic / ALC
    QAction *pTxPwrMeter;           // Power / SWR
    QAction *pTxOutMeter;

    bool Tx;
    METER_RX_TYPE RxType;
    METER_TX_TYPE TxType;
    SMETER_TYPE SmType;

    bool isVHF;

public:
    SMeterSDR(QWidget *pOpt, QWidget *parent = 0);
    ~SMeterSDR();

    void SetSMeterVal(double Value);
    void SetAdcLMeterVal(double Value);
    void SetAdcRMeterVal(double Value);
    void SetMicMeterVal(double Value);
    void SetPowerMeterVal(double Value);
    void SetSwrMeterVal(double Value);
    void SetAlcMeterVal(double gainDb);
    void SetMicLevelVal(double dBfs);       // the microphone peak at the TX DSP input, dBFS
    // FreeDV: on / off (the FDV meter comes and goes), and its status
    void SetFdv(bool on, const QString &mode);
    void SetFdvStatus(bool sync, double snrDb, const QString &callsign);

    void SetTx(bool state);
    void SetTxType(int type);
    void SetRxType(int type);
    int GetTxType();
    int GetRxType();
    void SetVHF(bool type);

    void saveSettings(QSettings *pS);
    void restoreSettings(QSettings *pS);

    QString dBmToText();
private:
    void paintEvent(QPaintEvent *event);
    void resizeEvent(QResizeEvent *event);
    void timerEvent(QTimerEvent *event);
    void mouseMoveEvent(QMouseEvent *event);
    void contextMenuEvent(QContextMenuEvent *event);
    void mousePressEvent(QMouseEvent *event);

    void drawDbm();
    void drawAdcL();
    void drawAdcR();
    void drawMic();
    void drawPower();
    void drawSWR();
    // two scales on the one meter, as the S-meter (dBm above, S below): the top value and
    // the bottom value, each with its pointer, limit bar and number
    struct DualScale
    {
        QVector<float> ticks;               // values with a long tick and a number
        QStringList labels;
        float redFrom, redTo;               // the red part of the scale (values; equal: none)
    };
    void drawDual(const DualScale &top, float (SMeterSDR::*posTop)(float), const DualCh &a, const QString &textA,
                  const DualScale &bot, float (SMeterSDR::*posBot)(float), const DualCh &b, const QString &textB,
                  bool peakHighA, bool peakHighB);
    void drawMicAlc();
    void drawPwrSwr();
    void drawIq();
    void drawRxSingle(bool sOnly);
    void drawFdv();
    float getPosFromSnr(float db);
    void drawAlcText(float w);      // "ALC -x dB" on the right (Mic meter)

    float getPosFromDbm(float dBm);
    float getdBmMin();
    float getDbmMax();

    float getPosFromAdcl(float val);
    float getAdclMin();
    float getAdclMax();

    float getPosFromAdcr(float val);
    float getAdcrMin();
    float getAdcrMax();

    float getPosFromMic(float val);
    float getMicMin();
    float getMicMax();

    float getPosFromPower(float val);
    float getPowerMin();
    float getPowerMax();

    float getPosFromSWR(float val);
    float getSWRMin();
    float getSWRMax();

    float getPosFromAlc(float gainDb);
    float getPosFromMicLevel(float dBfs);
    float getPosFromPwr(float w);
    float getPosFromSwrDual(float swr);
    float getPosFromIq(float dBfs);

private slots:
	void setValRnd();
	void setChangeDbmVal();
	void setChangeDbmLimits();

	void setColorParam(SM_PARAM param);

	void GetRxType(QAction * action);
	void GetTxType(QAction * action);
};

#endif // SMETERSDR_H
