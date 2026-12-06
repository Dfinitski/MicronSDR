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

#ifndef PANARAMA_H
#define PANARAMA_H

#include <search.h>
#include <vector>
#include <deque>
#include <functional>
#include <QElapsedTimer>
#include <QVector>
#include <QImage>
#include <QtGui>
#include <QThread>
#include <QPointer>
#include <QSlider>
#include "rgl.h"				// RglWidget, rgl::Context (the panorama on QRhi)
#include "PanaramDefines.h"
#include "PanoramOpt.h"
#include "DspUnit.h"
#include "Timer/Timer.h"
#include "PanFont.h"
#include "Pan3D.h"
#include "Pan3DStack.h"

//#define SIZE 512   // conflicts with SIZE from windows.h, unused
#define RULE_HEIGH 20.0f
#define TX_TO_RX_TIME 20
#define DISTANCE -10.0
#define APPOROACH 0.0
#define BUFF_SIZE 4096
#define CIRCLE_BUFF_SIZE 20
#define PAN_UPDATE 25
#define IMAGE_LEN 512
#define IMAGE_SUB_HEIGHT 1
#define NUM_COLOR 4
#define MIN_PX_DB 10
#define NUM_MEANE_BUFF CIRCLE_BUFF_SIZE

#define FREQ_OFFSET_LIMIT 500000




 #ifndef GL_MULTISAMPLE
 #define GL_MULTISAMPLE  0x809D
 #endif

 #ifndef GL_VERSION_1_2
 #define GL_TEXTURE_3D 0x806F
 #define GL_TEXTURE_WRAP_R 0x8072
 #define GL_CLAMP_TO_EDGE 0x812F
 #define GL_BGRA 0x80E1
 #endif

 #ifndef GL_VERSION_1_3
 #define GL_TEXTURE0 0x84C0
 #define GL_TEXTURE1 0x84C1
 #define GL_TEXTURE2 0x84C2
 #define GL_TEXTURE_CUBE_MAP 0x8513
 #define GL_TEXTURE_CUBE_MAP_POSITIVE_X 0x8515
 #endif

 #ifndef GL_VERSION_1_5
 #define GL_ARRAY_BUFFER 0x8892
 #define GL_ELEMENT_ARRAY_BUFFER 0x8893
 #define GL_READ_WRITE 0x88BA
 #define GL_STATIC_DRAW 0x88E4
 #endif

 #ifndef GL_EXT_framebuffer_object
 #define GL_RENDERBUFFER_EXT 0x8D41
 #define GL_FRAMEBUFFER_EXT 0x8D40
 #define GL_FRAMEBUFFER_COMPLETE_EXT 0x8CD5
 #define GL_COLOR_ATTACHMENT0_EXT 0x8CE0
 #define GL_DEPTH_ATTACHMENT_EXT 0x8D00
 #endif

typedef struct
{
	float offset;
	float scale;
}DBM_TRX_STATE;

class Panarama : public RglWidget
{
    Q_OBJECT

    Timer gridTimer;
    int autoStepFreq;
    int freqStart, freqEnd;
    double timeStart, timeEnd;
    DBM_TRX_STATE DbmRxState[NUM_BANDS+1];
    DBM_TRX_STATE DbmTxState;
    int currentBand;
    int TimerId;
    OBJECTS Object;
    OBJECTS LastPosObject;
    QCursor cursor;
    QPoint LastPos;
    QPoint ReleasePos;
    RANGE RangeFreq;
    CURSOR Cursor;
    TRXMODE TRxMode, TRxModeOld;
    bool isUpdate;
    bool IsWindow;
    bool IsCrossF1;
	PanFont *info_font;
	PanFont *dbm_font;
	PanFont *band_font;
	PanFont *cursor_font;
	PanFont *rule_font;             // the frequency labels of the scale: the font of the buttons (v308)
    QPixmap *pRulePixmap;
    GLuint RuleTexture;
    QPixmap *pLeftRange;
    GLuint LeftRange;
    QPixmap *pRightRange;
    GLuint RightRange;
    QVector<QImage> bgImage;     // background pictures from <exe>/Resources (PanoramOpt::bgFiles)
    QVector<GLuint> bgTexture;
    void drawBackgroundImage(int idx);
    QPixmap *pGlassPixmap;
    GLuint GlassTexture;
    double HeighRule;
    GLdouble PresPosX;
    GLdouble PresPosY;
    GLdouble MovePosX;
    GLdouble MovePosY;
    GLdouble PresPosX2;
    GLdouble PresPosY2;
    GLdouble MovePosX2;
    GLdouble MovePosY2;
    int sPosRule, dPosRule;
    GLfloat posRule;
    GLfloat lenRule;
    GLdouble sRuleYPos, dRuleYPos;
    GLdouble sRuleYPosTx, dRuleYPosTx;
    GLdouble ScaleWindowX;
    GLdouble ScaleWindowY;
    BACKGROUND BackgroundType;
    int sFreqDDS, dFreqDDS;
    int sFreqFilter1, dFreqFilter1;
    int numStepGridDDS;
    int numStepGridFilter;
    int SampleRate;
    GLdouble sDDSFreq, dDDSFreq;
    GLdouble sFilter, dFilter;
    GLdouble sBandPassLow, dBandPassLow;
    GLdouble sBandPassHigh, dBandPassHigh;
    GLdouble sPich, dPich;
    GLdouble sPich2, dPich2;
    int BandLow, BandHigh;
    int BandLow2, BandHigh2;
    int BandTxLow, BandTxHigh;

    bool IsFilter2;
    GLdouble sFilter2, dFilter2;
    GLdouble sBandPassLow2, dBandPassLow2;
    GLdouble sBandPassHigh2, dBandPassHigh2;
    QColor ColorFilter2;
    GLdouble sPosZoomPan, dPosZoomPan;
    GLdouble LimitMinDDSFreq;
    GLdouble LimitMaxDDSFreq;
    GLdouble LimitMinLowBand;
    GLdouble LimitMaxHighBand;
    GLdouble oy1;
    GLdouble oy2_5;
    GLdouble oy5;
    GLdouble oy10;
    GLdouble oy20;
    GLdouble oy30;
    GLdouble ox1;
    GLdouble ox2_5;
    GLdouble ox5;
    GLdouble ox10;
    GLdouble ox20;
    GLdouble ox30;
    float *pBuff;
    float **pCircleBuff;
    float MedianTimeBuff[7][BUFF_SIZE];
    float *BufWf;
    float *pSpBuff;
    int SizeSpBuff;
    int MeanBuff;               // frames in the moving average (computed)
    int meanSetting;            // "Spectrum rate" slider: averaging time in timer ticks
    int spectrumFramePeriod;    // ms between spectrum frames (0 = one per panorama timer tick)
    // Device frames (spectrumFramePeriod > 0): exponential smoothing instead of the moving
    // average, and the waterfall advances by frames instead of by redraws.
    float iirAlpha;             // 1 = no smoothing
    int   avgStepMs, avgPreMs;  // the SR step, ms; the averaging the frames already have, ms
    double averagingTau() const;
    int   wrSetting;            // WR slider value
    void  updateWaterfallRate();
    bool  iirValid;
    bool  newWfFrame;
    // Waterfall from device frames: one line per frame. The speed is the frame rate of the
    // device (Speed Slow/Normal/Fast = 100/50/25 ms, UCP byte 41; slower at low rates).
    // (The interpolation for more lines than frames, emitWfLines, is kept but not used.)
    std::vector<float> wfOld, wfNew, wfTarget;
    bool  wfOldValid;
    QElapsedTimer wfClock;
    qint64 wfFrameTime;         // ms, when the current frame came
    int   wfLinesTotal;         // lines of the current frame
    int   wfLinesDone;          // of them already written
    quint32 wfRand;             // xorshift state for the dithered intermediate lines
    void  writeWaterfallFrameLines();
    void  emitWfLines(int upTo);
    bool  wfLinesPending() const;

    // ---------- even pace of the device frames ----------
    struct PendingFrame
    {
        std::vector<float> db;
        double centerHz, spanHz;
        int    rate;
        float  comp;                // ATT / LNA compensation of this frame, dB
        float  gain;                // RF gain of this frame (LNA - attenuator), dB
        qint64 arrMs;               // when it came from USB
        double playMs;              // when it is shown
    };
    std::deque<PendingFrame> devQueue;
    double paceP;                   // measured frame period, ms
    double paceJ;                   // mean deviation of the arrival intervals, ms
    double paceLag;                 // delay USB -> SetDeviceFrame (peak, decaying), ms
    double paceNext;                // show time of the last queued frame
    qint64 paceLastArr;             // arrival of the previous frame
    bool   paceValid;
    int    paceOdd;                 // consecutive intervals far from paceP (period changed)
    double trxAccMs;                // TrxCnt counts 100 ms steps of device frames
    int    wfLinePeriodMs;          // 0 = every frame is a line
    std::vector<double> wfAcc;      // waterfall line being accumulated, linear power
    int    wfAccN;                  // frames in it
    double wfAccMs;                 // time covered by them
    double wfCarryMs;               // the time a line closed late (+) or early (-): the next one
                                    // makes up for it, the mean line rate is exact (WR)
    double wfAccF0, wfAccF1;        // its frequency range
    int    wfFramesPerLine() const;
    // receiver frequency on the Step grid (mouse tuning)
    int    tuneStepHz() const;
    int    wheelStepHz() const;         // the Step times the mouse wheel speed (>= 1 Hz)
    static int roundToStep(int hz, int step);
    int    snapFilterHz(int filterHz, int step = 0) const;	// step 0 = the Step setting
    int    snapDdsHz(int freqDDS) const;
    int    clampDdsHz(int freqDDS) const;   // panorama centre within 0 .. 35 MHz
    // dB scale, stored levels in the dB of the scale labels (saved): top for Semi-auto and
    // Manual, bottom for Manual; see AutosetDbm
    double lvlTopDb, lvlBottomDb;
    void   levelsFromDrag();            // dragging the dB scale sets the stored levels
    // ---- mouse over the panorama (spectrum area, not the filter):
    // tuning button (left; right when left-handed): the receiver and the filter jump to the
    // pointer and follow it on the Step grid; panning button: the panorama follows the
    // pointer, the receiver and the filter keep their frequencies
    enum { PAN_NONE, PAN_TUNE, PAN_DRAG };
    int    panMouse;
    int    panBaseFreqDDS, panBaseFilterHz;
    double panBaseFilter2;
    double panPressX;
    bool   leftHanded() const;
    void   panTuneToX(double x);
    // tuning drag: relative - the pointer movement times a speed that depends on the height
    // of the pointer in the panorama (bottom PAN_TUNE_HZPX_MIN .. top PAN_TUNE_HZPX_MAX Hz per
    // pixel, exponential); the receiver on a PAN_TUNE_GRID_HZ grid
    enum { PAN_TUNE_GRID_HZ = 10, PAN_TUNE_HZPX_MIN = 10, PAN_TUNE_HZPX_MAX = 500 };
    double panTuneAccHz;                // unrounded filter offset during the drag
    int    panLastPx;                   // pointer x (pixels) of the last move
    double panTuneHzPerPx(double y) const;
    void   panDragToX(double x);
    // frequency scale: a short left click (released within RULE_CLICK_MS, moved at most
    // RULE_CLICK_PX) retunes the panorama so the receiver (filter) is there; longer = old action
    enum { RULE_CLICK_MS = 300, RULE_CLICK_PX = 4 };
    bool   ruleClickPending;
    int    ruleClickObj;                // RULE or ZOOMER (the triangle on the scale)
    QElapsedTimer ruleClickTimer;
    void   ruleClickToX(double x);
    bool   isHamFilterHz(int filterHz) const;   // the filter frequency in an amateur band
    void   retuneKeepRx(int freqDDS);   // new panorama centre, the receiver keeps its frequency
    void   zoomerRecentre();            // triangle released: back to the centre, picture stays
    void   zoomerClick();               // short click on the triangle: the filter to the centre
    // Smooth scrolling: the waterfall moves continuously by a fraction of a line per redraw;
    // a new line slides in from above during one frame period (no 1 px steps)
    double curFramePlayMs;          // show time of the frame applied last
    // the remote mode (setRemotePacing): the frames released on an even clock from a small buffer
    bool   remotePacing, rpStarted;
    int    remoteFrameMs = 0;           // v402: the known period of the remote frames (0: measured)
    double rpAcc;
    qint64 rpLast;
    double wfLineMs;                // show time of the frame of the newest waterfall line
    double wfScrollShift() const;   // 0..1 line: how far the picture is still above its place
    // Sub-line positions without blending (blending two noisy lines lowers the contrast and
    // the waterfall flickers): every screen pixel takes either the upper or the lower line,
    // switching at its own fixed random moment - a dissolve, real samples only
    class WfRhi *wfRhi;                 // Qt 6 (rgl): the waterfall drawn with QRhi, AetherSDR method
    void   releaseDeviceFrames();
    void   applyDeviceFrame(const float *db, double centerHz, double spanHz, int rate, float comp, float gain);
    // RF gain (LNA - attenuator) of the frames: a change moves everything that holds levels -
    // the smoothed spectrum, the averages of the automatic levels, the dB scale, the waterfall
    // noise level - at once by the change of the noise floor it really caused (measured), so
    // the noise floor stays where it was on the screen (no jump and slow recovery after an ATT
    // or LNA step)
    bool   gainValid;
    float  lastGain;
    float  noiseRef;                // noise floor of the frames at the current gain (averaged)
    bool   noiseRefValid;
    void   shiftLevels(float d);
    // Noise floor of the visible part as the panorama automatic sees it (20th percentile of the
    // smoothed spectrum), per frame, in the dB of the scale without the ATT / LNA compensation;
    // with the gain of its frame (for ATT Auto)
    double floorDb;
    float  floorBin = 0.0f;         // the same floor in the bins of devSm (peakInPassband)
    bool   floorBinValid = false;
    float  floorGain;
    quint32 floorSerial, floorTaken;

    // ---------- device band scope frames (BS0) in absolute frequencies ----------
    struct DevFrame
    {
        std::vector<float> db;      // 4096 bins, display units (FPGA scale + calibration)
        std::vector<float> lin;     // the same as linear power (for averaging)
        double centerHz;
        double spanHz;
        int    rate;
        float  noiseDb;             // noise floor estimate of the frame
        qint64 timeMs;              // when it came (wfClock)
        bool   valid;
    };
    DevFrame devLast;               // newest frame
    DevFrame devSm;                 // smoothed spectrum (SR) in the frequencies of the newest frame
    // TX spectrum (txSmoothFrame): the power average (shown as devSm) and the peak hold line
    DevFrame devPeak;
    std::vector<float> txAvgLin, txPeakDb, txPeakView;
    bool   txAvgValid;
    double txAvgCenter, txAvgSpan;
    qint64 txAvgMs;
    int    txPeakN;                 // points in txPeakView (= SizeSpBuff when drawn)
    void   txSmoothFrame();
    bool   txFast = false;          // TONE / 2 TONE: short average, no peak line
    // The receiving state of the panorama levels, taken at the start of every transmission and
    // put back at its end (rxLevelsSave / rxLevelsRestore): the dB scale, the averaging of the
    // automatic levels, the waterfall noise level and the smoothed spectrum - so the automatics
    // go on from where they were and do not settle again on the data of the transmission
    struct RxLevelSnap
    {
        bool   valid;
        double offDb, lenDb;
        float  mMin[CIRCLE_BUFF_SIZE], mMax[CIRCLE_BUFF_SIZE];
        int    cnt, begin, lowDb, highDb;
        float  wfNoise;
        bool   wfNoiseValid;
        DevFrame sm;
    } rxSnap;
    QElapsedTimer rxHoldTimer;      // after the transmission: the first frames (the device still
    bool   rxHold;                  // switching back) go neither into the automatics nor the SR
    bool   rxHoldActive();
    // v390 / v391: the start of the radio - the automatic levels begin at the least sensitivity
    // (the waterfall black, the panorama trace under its scale) and come down to their targets;
    // the first START_HOLD_MS of frames (the ADC overload of the start) do not go into them
    QElapsedTimer startHoldTimer;
    bool   startHold = false;
    bool   startFill = false;            // the first frame after the hold fills the mean buffers
    // v393: the noise of the visible part when the program was used last (internal dB, the
    // waterfall's wfNoiseVis while receiving), saved in Options.ini [PanSettings] StartNoiseDb:
    // the levels of the next start begin START_ABOVE_NOISE_DB above it (no value yet: at 0 dB)
    float  lastNoiseDb = 0.0f;
    bool   lastNoiseValid = false;
    bool   txDupFix;                // TX with the receiver band scope: the floor at DUP_TX_FLOOR_DB
    void   rxLevelsSave();
    void   rxLevelsRestore();
    // Spectrum decimation (every k-th frame), now off: k = 1, every frame is smoothed
    enum { SM_CHAINS_MAX = 8 };
    int    smChains, smPhase;
    int    smChainCount() const;
    float  wfFillDb;                // noise model: mean power level, dB (smoothed)
    float  wfFillSpread;            // noise model: spread, 1 = exponential power (smoothed)
    quint32 wfNoiseRand;            // xorshift state of the synthetic noise
    float  noiseSample();           // one pixel of synthetic noise with the measured statistics
    // Areas without data are filled with synthetic noise written into the lines themselves
    qint64 wfRowsTotal;             // lines written since the start
    void   smoothDeviceFrame();
    DevFrame devCache[6];           // newest frame of every rate: fills the screen edges
    bool   devNewFrame;             // a frame came since the spectrum was composed
    std::vector<float> devRaw, devSmooth;
    double devKeyF0, devKeyF1;      // view the spectrum was composed for
    int    devKeyN;
    bool   devSmoothValid;
    float  dbLabelShift;            // dB scale labels: + 3 * rate - DEV_DISPLAY_REF_DB (true dBFS)
    float  levelComp;               // ATT / LNA compensation of the receiver levels, dB (0 = off)
    bool   adcClipOn;               // "ADC CLIP" shown
    GLuint ovfTex;                  // texture of the text, built for the current size
    int    ovfTexH, ovfTexW, ovfAreaH, ovfWinW;
    qreal  ovfDpr = 0;
    void   DrawAdcOvf();
    // Zoom with the right mouse button on the frequency scale: the point under the cursor
    // moves to the centre while zooming in (see mouseMoveEvent, RULE)
    double zoomAnchorS;             // screen x where the button was pressed
    double zoomerDragX;             // triangle offset while it is dragged (screen units)
    int    zoomerBaseDds;           // panorama (DDS) when the triangle drag started
    double zoomAnchorX;             // data coordinate under it
    double zoomCenterX;             // data coordinate at the screen centre (zooming out)
    void   updateDeviceSpectrum();
    // smoothed: from the smoothed frame (panorama line); average: mean power of the bins
    // covered by each pixel, weighted by the covered part (waterfall), else their maximum
    void   composeView(float *out, int n, double f0, double f1, bool smoothed, bool average);
    bool   sampleFrameAvg(const DevFrame &fr, double fa, double fb, float *val);
    float  wfNoiseBins;             // bins averaged in a waterfall pixel (synthetic noise)
    bool   sampleFrame(const DevFrame &fr, double fa, double fb, float *val);
    void   viewRangeHz(double *f0, double *f1);
    double screenXForHz(double f);
    // waterfall rows with the frequency range they were made for
    std::vector<double> wfRowF0, wfRowF1;
    std::vector<int>    wfRowN;
    int    wfRowsWritten;
    // raw levels of every waterfall line (dB x 100; WF_RAW_EMPTY = not written): a new palette
    // recolours the whole waterfall at once, as SDR++ does
    std::vector<qint16> wfRaw;
    bool   wfRecolorPending;
    void   recolorWaterfall();
    double wfNewF0, wfNewF1, wfOldF0, wfOldF1, wfTgtF0, wfTgtF1;
    int    wfNewN, wfOldN, wfTgtN;
    void   drawDeviceWaterfall();
    void updateMeanBuff();
    int CntUpdateBuff;
    int CircleCnt;

    QTimer TimerMeanBuff;
    QTimer TimerDrawFilterEdges;
    QTimer TimerDrawFilterEdges2;
    QTimer TimerDbmPos;
    QTimer TimerFilterPos;
    QTimer TimerFilter2Pos;
    QTimer TimerPichPos;
    QTimer TimerPichPos2;
    QTimer TimerAutosetDbm;
    QTimer TimerPeriodAutosetDbm;
    QTimer TimerPeriodGetMax;
    QTimer TimerTxToRx;

    bool IsPeriodGetMax;
    float minDbm;
    float maxDbm;
    bool IsChangedDbmLevel;
    GLdouble ScaleXPanoram;
    GLdouble sScaleRuleX, dScaleRuleX;
    GRID_SCALE_TYPE GridScaleType;
    GLdouble ValLenStep;

    GLdouble BeginX;
    GLdouble EndX;
    int StepCount;
	GLdouble Len;
	GLdouble Step;

	GLfloat LineSpBuff[BUFF_SIZE][2];
	QColor ColorTop, ColorBot, ColorLine, ColorSp, ColorFilter;
	// 2 vertices x 3 coordinates per spectrum point, up to BUFF_SIZE points (one per pixel)
	GLfloat ArrayV[BUFF_SIZE*6];
	GLfloat ArrayV2[BUFF_SIZE*6];
	GLfloat ColorV[BUFF_SIZE*4];

	GLdouble BeginGrid;
	GLdouble GridStep;
	int CountGridStep;
	int CntStepGrid;
	double StepNum;
	int PrecisionNum;
	GLdouble OffsetNum;

	QPoint LastPosPress;
	QPoint LastPosRelease;

	double LowRange;
	double HighRange;

	bool IsDrawFilterEdges;
	bool IsPressFilterEdges;
	bool IsDrawFilterEdges2;
	bool IsPressFilterEdges2;
	int AlphaColor;
	int AlphaColor2;
	int AlphaColorPich;
	int AlphaColorPich2;
	GLdouble AlphaColorCF;
	GLdouble AlphaColorCF2;

	GLdouble sOffsetDbm, dOffsetDbm;
	GLdouble AlphaColorDbm;
	GLdouble sLenDbmY, dLenDbmY;
	GLdouble StepDbm;
	int stepDb;
	int LowDb;
	int HighDb;
	GLfloat PosYNum, PosYNumTx;
	double offsetDbm, scaleDbm;

	float level_min;
	float level_max;
	float level_range;
	float level_multiplier;
	static const int levels_count = 256 * 6;
	// Waterfall colours: modes 0 = Gradient, 1 = Rainbow (formulas), 2.. = colour maps
	// (WfColorMaps.h) through a look-up table
	static const int WF_LUT_SIZE = 1024;
	unsigned char wfLut[WF_LUT_SIZE][3];
	int   wfLutMode;                // colour map the table was built for (-1 = none)
	void  buildWfLut(int mode);
	// Noise level of the VISIBLE part (device frames), smoothed: the waterfall colour range
	// is set from it - the noise lies in the dark start of the palette, as in SDR++
	float wfNoiseVis;
	bool  wfNoiseVisValid;
	// Band plan strip at the top of the panorama (Display -> Panorama -> Band plan)
	GLdouble bandPlanInset;         // its height (GL units, 0 = off): the top labels move down
	int   infoFontDescent;          // pixels, for placing the band plan labels
	PanFont *bandplan_font;          // band plan labels: plain white, no outline
	void  DrawBandPlan();
	// 3D panorama (button 3D, after deskHPSDR): the upper 40 % of the waterfall area shows the
	// spectrum history in perspective (Pan3D, made in a worker thread), the waterfall below it
	Pan3D *pan3d;
	bool   pan3dOn;
	GLuint pan3dTex;                // texture of the picture (rgl::Context, the size of the picture)
	int    pan3dTexW, pan3dTexH;
	std::vector<unsigned char> pan3dImg;   // the picture shown (RGBA, top row first)
	int    pan3dImgW, pan3dImgH;
	bool   pan3dImgNew;             // not uploaded yet
	double pan3dNextMs;             // next capture (16 per second, wfClock)
	int    pan3dHeightPx() const;   // height of the 3D part, pixels (0 = off or no room)
	void   pan3dCapture(const float *line);   // a new waterfall line -> the history
	void   drawPan3D(double yTop, int hPx);
	// the "Stacked" look of the 3D panorama (Options -> Display -> Spectrum -> 3D panorama, after
	// AetherSDR 3DSS): the spectra kept by Pan3DStack, drawn here every frame (they move to the
	// back continuously between two captures)
	Pan3DStack *pan3dStack;
	Pan3DStack::Mesh pan3dMesh;
	std::vector<float> pan3dCurtXyz, pan3dLineXyz;	// the mesh in the panorama's coordinates (x, y, z)
	double pan3dRowMs;              // wfClock of the last capture
	bool   pan3dStacked() const;    // the Stacked look chosen
	void   drawPan3DStack(double yTop, int hPx);
	void   drawPan3DMarker(double yTop, int hPx);   // the receiver triangle at its front edge
	int last_update;
	int waterfall_mode;

	GLdouble SaveOffsetDbm;
	GLdouble SaveLenDbmY;

	int IndxSubTexture;
	int NumLineTextures;
	int CntLinesTexture;
	double CntLineSpeed;		// fractional: the waterfall speed need not be a whole number of frames per line
	double LineSpeedMax;

	static const int WF_TEX_W_CNT = 8;
	static const int WF_TEX_H_CNT = 3;

	GLubyte	pNewLineImage[WF_TEX_W_CNT * IMAGE_LEN][NUM_COLOR];

	ACTION_OBJECT ActionObject;

    GLfloat Vis;
    GLuint Texture;
    GLfloat rotationX;
    GLfloat rotationY;
    GLfloat rotationZ;
    QPoint lastPos;

    bool IsVisibleInfo;
    double SignalDds;
    double SignalFilter;
    double SignalBandLow;
    double SignalBandHigh;
    double SignalFilter2;
    double SignalBandLow2;
    double SignalBandHigh2;

    QTimer TimerSignalDds;
    QTimer TimerSignalFilter;
    QTimer TimerSignalBandLow;
    QTimer TimerSignalBandHigh;
    QTimer TimerChangedFilter;

    PAN_OPTION PanOption;
    float CalibrateLevel;
    int CntMeaneBuff;
    int CntBegin;
    float MeanMin[NUM_MEANE_BUFF];
    float MeanMax[NUM_MEANE_BUFF];
    bool IsStart;
    bool IsGridChanged;
    bool IsMoveGrid;
    bool IsDamping;
    double StepMoveGrid;
    double StepDamping;
    QPoint FirstPos;
    QPoint SecondPos;
    QTimer TimerMousePos;
    int CntLenMove;
    int pitchVal;
    bool rttyOn = false;
    int rttyCentre = 2210, rttyShift = 170;
    int pitchVal2;                  // CW tone of the second receiver
    SDRMODE Mode2;                  // mode of the second receiver (drawing)
    int rxFocus;                    // active receiver: 0 = RX1, 1 = RX2
    bool txViewSaved;
    int txSaveDds;
    double txSaveZoom, txSavePos;
    bool txFix;                     // TX spectrum on the screen: fixed dB scale, centred, no moving
    double txZoomMin;               // the widest zoom then (the TX spectrum span)
    double txSaveOffDb, txSaveLenDb;// the dB scale before it
    void txFixLevels();
public:
    // the network spots (SpotNet: DX cluster, POTA, SOTA, PSK Reporter), drawn as SDROxide does:
    // a box with the callsign (the colour of its kind) and a small tag of the kind, in lanes from
    // the bottom (the oldest edge) of the waterfall up; a leader from the signal to the box, a
    // faint vertical line over the signal through the waterfall; fading out in the last quarter
    // of the max age. A click on a box: spotClicked (the main window tunes to it).
    struct SpotMark
    {
        double  hz;
        QString call, tag, mode, tip;
        QColor  color;
        float   alpha;
    };
    void   setSpots(const QVector<SpotMark> &marks);
    void   setSpotStyle(bool show, int size, int lanes);   // size 0 small, 1 medium, 2 large
    void   tuneToHz(double hz);                 // as a tuning click at hz (the panorama stays)
    bool   txAnywhere;                          // transmitting allowed everywhere: the TX shade everywhere
    void   setTxAnywhere(bool on) { txAnywhere = on; }
    void setLevelComp(float db) { levelComp = db; }   // dB scale and cursor level: ATT / LNA compensation
    // the scale labels = the FPGA scale of the device frames + this: 3 * rate (the bin width of
    // the frame shown) + the ATT / LNA compensation (the WB window takes its levels to the same scale)
    float labelShiftFromFpga() const;
    void setAdcClip(bool on);       // "ADC CLIP" on the panorama while on (the CLIP byte of RX0)
private:
    QVector<SpotMark> spotMarks;
    struct SpotBox { QRect r; int sigX; int idx; };
    QVector<SpotBox> spotBoxes;     // laid out by the last paint (pixels), for the mouse
    bool spotShow = true;
    int  spotSize = 1, spotLanes = 5, spotFontSize = -1;
    int  spotHover = -1;
    bool spotPress = false;         // the press was on a spot box: its move / release ignored
    // each box (its fill, border and text) drawn by QPainter into a texture (anti-aliased text),
    // put on the screen 1:1 at whole pixels; cached by callsign, tag, colour, hover and size
    struct SpotTex { GLuint id; int w, h; };
    QHash<QString, SpotTex> spotTex;
    QFont spotCallQf, spotTagQf;
    void spotTexClear();
public:
    // the GL objects (textures, font lists) freed while the window and its GL context still
    // exist (the main window closeEvent); afterwards nothing is drawn and the destructor makes no
    // GL calls (at exit the context of the widget may already be gone: a crash on close)
    void releaseGL();
    // v335: the dB scale is a widget of its own beside the panorama (DbScale, WdgGraph; v336 right):
    // the panorama starts at its edge. Its mouse events come here as those of the dB panel.
    void setDbScale(QWidget *w) { dbScale = w; }
    double wfMsPerRow() const;      // v336: the time of one waterfall line, ms (0: not running)
    static QColor bandPlanColorAt(double hz);   // v340: the band plan colour (Soft) at a frequency
    friend class DbScale;
    int framesPainted = 0;          // v329: the frames drawn (the main window shown after the first ones)
private:
    QPointer<QWidget> dbScale;      // v335: the dB scale widget (repainted when the scale changes)
    bool dbExternal = false;        // v335: the event comes from the dB scale widget: the dB panel
    double dbSig[7] = {};           // v335: the scale as last drawn (the widget repainted on a change)
    bool glReleased = false;
    SpotTex spotBoxTex(const SpotMark &m, bool hover, int w, int h);
    void DrawSpots();
    int  spotAt(const QPoint &p) const;
    bool autoLevelsInTx() const;    // TX, receiver on the screen (DUP on), not stopped: automatic levels on
    bool txMouseAllowed(Qt::MouseButtons b, int obj) const;   // transmission: zoom (and dB scale) only             // the TX dB scale: +20 .. -100 (labels), grid 10 dB
	int TxVfo;
    int FreqVfoB;
    SDRMODE Mode;
    int TrxCnt;
    int bandNum;
    bool isOutOfRit;
    bool isRitOn;
    bool xitOn = false;
    int  xitHz = 0;
    int ritValue;
    int signalRitValue;
    int sRitValue, dRitValue;
    float sRit, dRit;
    int ritLimLow, ritLimHigh;
    float glRitLimLow, glRitLimHigh;
    int currentFilter1Freq;
    float alphaRitLim;
    QTimer timerAlphaColor;
    int fps;

public:
    PanoramOpt *pPanOpt;

    Panarama(QWidget *pOpt,QWidget *parent = 0);
    ~Panarama();

    void readSettings(QSettings *pSettings);
    void writeSettings(QSettings *pSettings);

    void SetSpectrumBuffer(float *pBuffer, int Size);
    void SetSampleRate(int Freq);
    int  GetSampleRate();
    void SetDDSFreq(int Freq);
    int  GetDDSFreq();
    void GetBandFilter(double &Low, double &High);
    void SetBandFilter(int Low, int High);
    void SetFilter(int Freq);
    int  GetFilter();
    void SetPitch(int Freq);
    int  GetPitch();
    int  GetPitch2();               // CW tone of the second receiver
    // Active receiver: 1 = the second one. SetMode / SetBandFilter / GetBandFilter / SetPitch
    // then work on the second receiver (its own mode, filter and CW tone)
    void setRxFocus(int r);
    void centerOnReceiver();        // the receiver to the middle of the screen
    void txViewOn(double centerHz, double spanHz);     // TX with DUP off: window on the TX spectrum
    void txViewOff();                                   // the view before it back
    void txDupLevelsOn();                               // TX with the band scope (DUP on, CW): fixed floor
    bool rx2Active() const { return rxFocus == 1 && IsFilter2; }
    int  filter2Hz() const;          // VFO B offset from the panorama centre, Hz
    void setFilter2Hz(int hz);
    void panTune2ToX(double x);
    int  rxFocusNow() const { return rxFocus; }
    void SetCalibrateK(float Val);
    float GetfreqForMaxLevel();
    void SetTxBandFilter(int Low, int High);
    // RTTY decoder on: two lines at the mark and the space (the centre +- shift / 2, audio Hz from
    // the dial, on the side of the sideband) instead of the pitch line; no TX shade (receive only)
    void setRttyMarks(bool on, int centreHz, int shiftHz = 170) { rttyOn = on; rttyCentre = centreHz; rttyShift = shiftHz; }
    void SetBand(int band);
    void SetLowBand(int Freq);
    void SetHighBand(int freq);
    void SetLockScreen(bool state);
    void SetLockBandFilter(bool state);
    void SetLockFilter(bool state);
    void SetLockGrid(bool ssate);
    void SetTRxMode(TRXMODE Mode);
	TRXMODE GetTrxMode();
    void Start();
    void startLevelsDark();             // v391: the radio was switched on (MicronSDR::OnStart)
    void Stop();
    void SetScaleGrid(float Value);
    float GetScaleGrid();
    void Filter2On(bool state);
    bool IsFilter2On();
    void SetFilter2(int Freq);
    int GetFilter2();
    void GetBandFilter2(double &Low, double &High);
    void SetBandFilter2(int Low, int High);
    bool IsFilter2OnPanoram();
    void SetMode(SDRMODE mode);
    double zoomPos() const { return sPosZoomPan + dPosZoomPan; }
    void   setViewState(double zoom, double pos);  // zoom and its pivot (band button memory)
    // v372: the view's width a step of 24, 48, 96, 192 ... kHz wider (+1) or narrower (-1), as the
    // [-] [+] of AetherSDR's MicronSDR branch (stepMicronViewWidth): narrower around the receiver,
    // wider around the screen's centre; false if no step (the end of the series, FT, TX, a drag)
    bool   stepViewWidth(int dir);
    // the widest zoom of the device (SDR-Micron: its 48 kHz; 1.0 = the whole band scope)
    double devZoomMin = 1.0;
    void   setDeviceSpanMax(double spanHz);
    bool   zoomLocked = false;          // FT mode: no zoom by hand (48 kHz, the filter in the centre)
    void GetPeak(int *freq, float *dbm);

    bool IsMoveUpdate;
    bool LockGrid;
    bool LockScreen;
    bool LockBand;
    bool LockFilter;
    bool IsChangedFilter;
    bool IsEnableSp;
    int MeanVal;
    QPoint posPress, posMove;
    int getFps() {return fps;};
    // 3D panorama on / off (button 3D)
    void set3D(bool on);
    bool is3D() const { return pan3dOn; }
    bool IsXvrt;

public slots:
	void SetVisibleInfo(int state);
    void SetSpectrRate(int Val);
    // Spectrum frames come from the device at their own rate (BS0 ~ every 100 ms):
    // the averaging depth is converted so that the averaging time stays the same.
    void setSpectrumFramePeriod(int ms);
    // Band scope frame of the device: 4096 bins (display units), its centre, width and rate,
    // and when it came from USB (monotonic ms, MicronTrx::monoMs). The frames are queued
    // and shown at an even pace (USB timing jitter removed), see releaseDeviceFrames.
    // levelCompDb: ATT / LNA compensation of the levels of this frame (the attenuator and LNA
    // it was made with), dB; 0 = none (also the TX spectrum)
    void SetDeviceFrame(const float *db, double centerHz, double spanHz, int rate, qint64 arrivalMs, float levelCompDb = 0.0f, float gainDb = 0.0f);
    // Auto RF: how far the strongest bin in the passband of the active receiver stands above the
    // noise floor of the view (dB; -1000: no spectrum) - a signal in the filter
    double peakInPassband();
    void   setTxFast(bool on) { txFast = on; txAvgValid = false; isUpdate = true; }
    void   resetTxSpectrum() { txAvgValid = false; isUpdate = true; }   // a new transmission: averages from new
    // ATT Auto: the noise floor of the last frame shown (see floorDb), if not taken yet
    bool takeNoiseFloor(double *db, float *gain);
    // frames until the smoothed spectrum has settled after a level change (90 %)
    int  smoothSettleFrames() const;
    // Requested frame period (Speed Slow/Normal/Fast = 100/50/25 ms); the real one is measured
    void setFramePacing(int nominalMs);
    // the remote mode: the frames shown on an even clock from a buffer of about one frame
    // (releaseDeviceFrames), not by their arrival
    // v402: periodMs - the period of the frames the remote mode shows (MicronTrx::remoteFramePeriodMs:
    // the server's 15 frames a second, or half the period of a slower one with its interpolated
    // frame between); 0: not known yet (measured as on USB)
    void setRemotePacing(bool on, int periodMs = 0)
    {
        if(on != remotePacing) { remotePacing = on; rpStarted = false; }
        remoteFrameMs = on ? periodMs : 0;
    }
    // Waterfall line period, ms (Speed Slow / Normal = 100 / 50; 0 = one line per frame).
    // The device always sends its fastest frames (all go into the spectrum smoothing); a line
    // is the power mean of the frames of its period.
    void setWaterfallLinePeriod(int ms);
    // Frequency window shown on the screen (the band scope follows it)
    double viewCenterHz();
    // the screen centre minus the panorama centre (DDS), Hz: zoomed with the pivot off the
    // middle the screen centre is not the DDS frequency
    double viewCentreOffsetHz();
    double viewSpanHz();
    // Current SR / WR values as text for the slider labels
    QString spectrumRateText() const;
    // the SR slider: the step of its time constant (ms) and the averaging the frames already
    // have beyond the others (ms, taken off it): 20 / 0, the remote mode 20 / 17
    void setAveragingStep(int stepMs, int preAvgMs);
    QString waterfallRateText() const;
    void SetWaterfallRate(int Val);
    void SpectrumEnable(bool State);
	void SetSetupFilterMaxLevel();
    void SetTxVfo(int val);
    void SetStepFilter(int index);
    void SetStepDDS(int index);
    void setRit(bool state);
    bool isRit();
    void setRitValue(int value);
    int getRitValue();
    void setXit(bool state);            // XIT: the TX frequency shifted by xitHz (the TX shade too)
    void setXitValue(int value);
    int  xitShift() const { return xitOn ? xitHz : 0; }

private:
    void initializeGL();
    void paintGL();
    void resizeGL(int width, int height);
    void createFonts();
    void drawCrosshair();
    void timerEvent(QTimerEvent *event);
    void wheelEvent(QWheelEvent *event);
    void enterEvent(QEnterEvent *event);
    void leaveEvent(QEvent *event);
    void mousePressEvent(QMouseEvent *event);
    void mouseMoveEvent(QMouseEvent *event);
    void mouseReleaseEvent(QMouseEvent *event);
    void MedianFilter(float *pIn, int size);
    int faceAtPosition(const QPoint &pos);
    void DrawBackground();
    void DrawSpectr();
    void DrawRule();
    void DrawGrid();
    void DrawFilter();
    void DrawCursor();
    void DrawDbm();
    void DrawWaterfall();
    void DrawZoomer();
    void DrawInfo(GLdouble X, GLdouble Y, QString Str, QColor color);
    void SetStepGrid();
    void SetStepDbm();
    void UpdateLevels();
    void GetRGB(float Value, GLubyte *red, GLubyte *green, GLubyte *blue);
    void MakeSubTexture();
    float GetMin(float *pBuff, int Size);
    float GetMax(float *pBuff, int Size);
    float GetMean(float *pBuff, int Size);
    int getBandNum();
    void updateDbmState();
    QString freqToStr(double freq);
	void draw_filter_rect(int freq, int low, int high, QColor color, bool draw_edge, QColor edge_color, GLdouble z_pos);
	void draw_filter_center(int freq, QColor color, QColor higlight_color, GLdouble z_pos);
	void draw_filter_info(int vfo, int freq, int low, int high, bool show_rxtx_mark, bool is_tx, bool visible_filter_info, bool draw_on_left_side, QString vfo_name);

private slots:
	void MeanTimer();
	void FilterEdges();
	void FilterEdges2();
	void DbmPos();
	void FilterPos();
	void Filter2Pos();
	void PichPos();
	void PichPos2();
	void AutosetDbm();
	void SetPowerComp(int Index);
	void ChangedAlphaColorSp(int Val);
	void SetTypeAutomatic(int Type);
    void SlotChangedParametersFreq();
    void SlotChangedSettings();
    void SlotChangeFilter();
    void SlotPeriodGetMax();
    void SlotTxToRx();
    void SlotMousePos();
    void SlotRitColor();

signals:
	void ChangeCentrFreq(int Freq);
	void ChangeFilterFreq(int Freq);
	void ChangeFilterHighFreq(int Freq);
	void ChangeFilterLowFreq(int Freq);
	void ChangeFilterFreq2(int Freq);
	void ChangeFilterHighFreq2(int Freq);
	void ChangeFilterLowFreq2(int Freq);
	void ChangeStepDDS(int val);
	void ChangeWheelHz(int hz);			// mouse wheel: move the panorama and the receiver by hz
	void ChangeZoom(double val);
	void ChangeZoomPos(double val);
	void IsOnFilter2(bool);
	void rxFocusRequest(int rx);		// click on a receiver's filter: 0 = RX1, 1 = RX2
	void spotClicked(double hz, QString mode, QString call);	// a click on a spot box
    void ChangedDbm(double offsetDb, double scalseDb);
    void ChangeRitValue(int Freq);

    void changedFps(int);
};

// v335: the dB scale beside the panorama, solid as the frequency scale (the colours of the
// status bar: color.statusbar.background, the edge line color.statusbar.line), the labels and
// the ticks of the panorama's dB scale; the whole height of the panorama. v336: at the right of
// the panorama (as AetherSDR), beside the waterfall the time scale (0 at the newest line).
// v337: the frequency scale goes on over it ("Hz" there), the up-down arrow cursor over it. Its mouse events
// go to the panorama as those of its dB panel (left drag: the level, right drag: the range).
// v338: a left drag on the time scale sets the waterfall speed (the WR slider; up slower).
class DbScale : public QWidget
{
public:
    static const int WIDTH = 35;            // as the dB panel drawn in the panorama was
    static const int HEADER_H = 22;         // v356: the button row over it (AetherSDR PanadapterHeader::kHeight)
    DbScale(Panarama *p, QWidget *parent);
protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;
private:
    void forward(QMouseEvent *e);
    bool onRule(int y) const;           // v337: the part of the frequency scale over the strip
    bool onTime(int y) const;           // v338: the time scale (below the frequency scale)
    Panarama *pan;
    QPointer<QSlider> rateSlider;       // v338: the WR slider: a drag on the time scale sets it
    bool rateDrag = false;
    int rateY0 = 0, rate0 = 0;
public:
    void setRateSlider(QSlider *s) { rateSlider = s; }
private:
    bool held = false;
};

#endif // PANARAMA_H
