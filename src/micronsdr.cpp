#include "micronsdr.h"
#include "DfnrFilter.h"
#include "WbScope.h"
#include "Theme.h"
#include "Frameless.h"
#include <QVariantAnimation>
#include <QEasingCurve>
#include <QAbstractButton>
#include <QMouseEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QTextDocumentFragment>
#include <QSignalBlocker>
#include <QWindow>
#include <QOperatingSystemVersion>
#include <QScreen>
#include "HeapCheck.h"
#include "FwLoader.h"
#include "ConfigFile.h"
#include <QGraphicsOpacityEffect>
#include <QShortcut>
#include <QPointer>
#include <QVBoxLayout>

// SDR-Micron (a receiver): the transmitter controls kept disabled whatever enables them again
// (the mode, the band, the start / stop logic of the window enable MOX / TONE / ... by themselves)
class TxLockFilter : public QObject
{
public:
    explicit TxLockFilter(QObject *parent) : QObject(parent) {}
    bool locked = false;
protected:
    bool eventFilter(QObject *o, QEvent *e) override
    {
        if(locked && e->type() == QEvent::EnabledChange)
        {
            QWidget *w = qobject_cast<QWidget *>(o);
            if(w && w->isEnabled())
                QTimer::singleShot(0, w, [this, w]() { if(locked) w->setEnabled(false); });
        }
        return false;
    }
};
#include "FtWaterfall.h"
#include "FtxMapView.h"
#include <QProcess>
#include <cstring>
#include <QElapsedTimer>
#include <cmath>
#include <QPointer>
#include <QVector>
#include <functional>
#include <algorithm>
static const int BAR_BTN_W = 36;           // the buttons of the bottom bar (CW, CWD, FTX, ...)
static const int MODE_BTN_W = 40;          // the mode buttons (AM .. DIGU)
// two-tone test (2 TONE), Hz: not 700 / 1900 - at 48 kHz their envelope repeats every 40 samples
// exactly, so PureSignal (calcc) sees only 40 amplitudes and some of its bins never fill
static const double TWO_TONE_F1 = 703.0;
static const double TWO_TONE_F2 = 1897.0;
static void fftRadix2(float *re, float *im, int n);     // below (TX spectrum, frequency calibration)

// Calls a function on a left mouse click on a widget (the VOL label: what the slider sets)
class LeftClickWatcher : public QObject
{
public:
    LeftClickWatcher(QObject *parent, std::function<void()> cb) : QObject(parent), callback(cb) {}
protected:
    bool eventFilter(QObject *o, QEvent *e) override
    {
        if(e->type() == QEvent::MouseButtonPress && static_cast<QMouseEvent *>(e)->button() == Qt::LeftButton)
        {
            // (event filters get the mouse of a disabled widget too: a disabled one has no menu)
            QWidget *w = qobject_cast<QWidget *>(o);
            if(w && !w->isEnabled())
                return true;
            callback();
            return true;
        }
        return false;
    }
private:
    std::function<void()> callback;
};

// The hand cursor over a label that opens a menu (VOL, Drive). setCursor() alone does not hold on
// a QLabel with rich text (its text control sets the cursor back while the mouse moves over it):
// the override cursor of the application while the mouse is over the label (not while the menu is open)
class HandCursorWatcher : public QObject
{
public:
    explicit HandCursorWatcher(QObject *parent) : QObject(parent) {}
    ~HandCursorWatcher() { off(); }
protected:
    bool eventFilter(QObject *o, QEvent *e) override
    {
        switch(e->type())
        {
            case QEvent::Enter:
            case QEvent::MouseMove:
            case QEvent::HoverMove:
            {
                QWidget *w = qobject_cast<QWidget *>(o);
                if(!on && w && w->isEnabled() && w->underMouse() && QApplication::mouseButtons() == Qt::NoButton)
                {
                    QApplication::setOverrideCursor(Qt::PointingHandCursor);
                    on = true;
                }
                break;
            }
            case QEvent::Leave:
            case QEvent::Hide:
            case QEvent::MouseButtonPress:          // the menu opens: the normal cursor in it
            case QEvent::EnabledChange:
                off();
                break;
            default:
                break;
        }
        return false;
    }
private:
    bool on = false;
    void off()
    {
        if(on)
        {
            QApplication::restoreOverrideCursor();
            on = false;
        }
    }
};

// Calls a function when a widget is resized (the power / SWR display stays centred)
class ResizeWatcher : public QObject
{
public:
    ResizeWatcher(QObject *parent, std::function<void()> cb) : QObject(parent), callback(cb) {}
protected:
    bool eventFilter(QObject *, QEvent *e) override
    {
        if(e->type() == QEvent::Resize || e->type() == QEvent::Show || e->type() == QEvent::Move)
            callback();
        return false;
    }
private:
    std::function<void()> callback;
};

// A space of a box layout whose size is set from outside (MicronSDR::alignNoiseGroup): it wants
// hintW, may get down to minW and never more than hintW (the rest of the row goes elsewhere).
// Empty as a QSpacerItem: no layout spacing of its own.
class CentreGap : public QSpacerItem
{
public:
    CentreGap() : QSpacerItem(0, 0, QSizePolicy::Preferred, QSizePolicy::Minimum) {}
    int minW = 0, hintW = 0;
    QSize minimumSize() const override { return QSize(minW, 0); }
    QSize sizeHint() const override { return QSize(hintW, 0); }
    QSize maximumSize() const override { return QSize(hintW, QLAYOUTSIZE_MAX); }
    Qt::Orientations expandingDirections() const override { return Qt::Orientations(); }
};
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#include <QFileInfo>
#include <QFile>
#include "SliderValueLabel.h"
#include "StatusBar.h"
#include "BandPlan.h"
#include "TciServer.h"
#include "FtPanel.h"
#include "Js8Panel.h"
#include "SpotNet.h"
#include "RemoteDialog.h"
#include "RemoteDsp.h"
#include <QColorDialog>
#include "CwSender.h"
#include "CwPanel.h"
#include "CwDecoder.h"
#include "CwdPanel.h"
#include "RttyDecoder.h"
#include "RtdPanel.h"
#include "FdvPanel.h"
#include "ui_micronsdr.h"

#include <QList>
#ifdef Q_OS_WIN
#include <dbt.h>
#include <windows.h> // for Sleep
#endif

#include <QList>
#include <search.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <QtCore>
#include <QtGlobal>
#include <QFontDatabase>
#include <QShortcut>

// v396: the width of the station memory panel by its left edge. The splitter's handle is a 1 px
// line (the panel joins the dB scale, v377): too thin to take, so an invisible strip over it,
// MEM_GRIP_W px wide, takes the mouse (the cursor of sizing) and moves the partition. The width
// MEM_PANEL_MIN .. MEM_PANEL_MAX px (not a large range); kept with the splitter (GraphSplitterPos).
static const int MEM_PANEL_MIN = 250, MEM_PANEL_MAX = 400, MEM_GRIP_W = 7;

class MemPanelGrip : public QWidget
{
public:
    MemPanelGrip(QSplitter *sp) : QWidget(sp->parentWidget()), s(sp)
    {
        setObjectName("memPanelGrip");
        setCursor(Qt::SizeHorCursor);
        setAttribute(Qt::WA_NoSystemBackground);
        setToolTip(QString());
        // follows the partition: the sizes of both sides and of the splitter
        s->installEventFilter(this);
        for(int i = 0; i < s->count(); i++)
            s->widget(i)->installEventFilter(this);
        place();
    }
    void place()
    {
        QWidget *panel = s->count() >= 2 ? s->widget(1) : nullptr;
        if(!panel || !panel->isVisible() || panel->width() < 2)
        {
            hide();
            return;
        }
        const QPoint p = panel->mapTo(parentWidget(), QPoint(0, 0));
        setGeometry(p.x() - MEM_GRIP_W / 2, p.y(), MEM_GRIP_W, panel->height());
        show();
        raise();
    }
protected:
    bool eventFilter(QObject *o, QEvent *e) override
    {
        switch(e->type())
        {
        case QEvent::Resize: case QEvent::Move: case QEvent::Show: case QEvent::Hide:
            if(!dragging)
                QTimer::singleShot(0, this, [this] { place(); });
            break;
        default:
            break;
        }
        return QWidget::eventFilter(o, e);
    }
    void paintEvent(QPaintEvent *) override {}     // invisible: the 1 px line of the splitter stays
    void mousePressEvent(QMouseEvent *e) override
    {
        if(e->button() != Qt::LeftButton || s->count() < 2 || s->findChild<QVariantAnimation *>("memPanelSlide"))
            return;
        dragging = true;
        x0 = e->globalPosition().toPoint().x();
        w0 = s->sizes().value(1);
    }
    void mouseMoveEvent(QMouseEvent *e) override
    {
        if(!dragging)
            return;
        const QList<int> sz = s->sizes();
        const int total = sz.value(0) + sz.value(1);
        const int w = qBound(MEM_PANEL_MIN, w0 - (e->globalPosition().toPoint().x() - x0), MEM_PANEL_MAX);
        s->setSizes(QList<int>() << total - w << w);
        place();
    }
    void mouseReleaseEvent(QMouseEvent *) override
    {
        dragging = false;
        place();
    }
private:
    QSplitter *s;
    bool dragging = false;
    int x0 = 0, w0 = 0;
};

int crBand = 0;
int crMode = 0;

QString pathTmp(QDir::homePath());

int compare(const void * a, const void * b)
{
  return ( *(float*)a - *(float*)b);
}

double DbToVal(double Db)
{
    return (qPow(10.0,0.1*(48-Db)));
}
double DbToValMic(double Db)
{
    return (qPow(10.0,0.05*(Db)));
}

float DecreaseExp(float Ti)
{
    return (1.0 - qExp(Ti));
}

template< typename T >
T GetMax(T array[], int size)
{
  T t = array[0];
  for(int i = 1; i < size; i++)
  {
      if(t < array[i])
          t = array[i];
  }
  return t;
}

const int FilterLowFreq[NUM_MODES][NUM_FILTERS] = 	{	{-1800, -2000, -2400, -2700, -3000, -3300, -3700, -4500},
                                                        {    0,     0,     0,     0,     0,     0,     0,     0},
                                                        { -1250, -1500, -1650, -2000, -2500, -3250, -4000, -5000},
                                                        { -1250, -1500, -1650, -2000, -2500, -3250, -4000, -5000},
                                                        { -1250, -1500, -1650, -2000, -2500, -3250, -4000, -5000},
                                                        { -1250, -1500, -1650, -2000, -2500, -3250, -4000, -5000},
                                                        { -25, 	 -50,   -100,  -200,  -300,  -500,  -750,  -1000},
                                                        {    0,     0,     0,     0,     0,     0,     0,     0},
                                                        {    0,     0,     0,     0,     0,     0,     0,     0},
                                                        {-1800,  -2000, -2400, -2700, -3000, -3300, -3700, -4500},
                                                        {    0,     0,     0,     0,     0,     0,     0,     0},
                                                        { -5000,  -5000,  -5000,  -5000,  -5000,  -5000,  -5000,  -5000}};

const int FilterHighFreq[NUM_MODES][NUM_FILTERS] = 	{	{    0,     0,     0,     0,     0,     0,     0,     0},
                                                        { 1800,  2000,  2400,  2700,  3000,  3300,  3700,  4500},
                                                        { 1250,  1500,  1650,  2000,  2500,  3250,  4000,  5000},
                                                        { 2500,  3000,  3300,  4000,  5000,  6500,  8000,  10000},
                                                        { 2500,  3000,  3300,  4000,  5000,  6500,  8000,  10000},
                                                        { 2500,  3000,  3300,  4000,  5000,  6500,  8000,  10000},
                                                        {    0,     0,     0,     0,     0,     0,     0,     0},
                                                        {   25,	   50,    100,   200,   300,   500,   750,  1000},
                                                        {    0,     0,     0,     0,     0,     0,     0,     0},
                                                        {    0,     0,     0,     0,     0,     0,     0,     0},
                                                        { 1800,   2000,  2400,  2700,  3000,  3300,  3700,  4500},
                                                        { 5000,   5000,  5000,  5000,  5000,  5000,  5000,  5000}};

static float LastToneFilterLow = 0;
static float LastToneFilterHigh = 0;
static int VolumeTxToRx = 0;
static double tmpMicScale = 1.0;

void audioCallBack4(const void *In, void *Out, unsigned long FrameCount, void *UserData)
{
    MicronSDR *pExpSdr = (MicronSDR*)UserData;
    DspUnit *pDsp = pExpSdr->pDsp;
    static float rxDspInL[8192], rxDspInR[8192];    // the receiver IQ as it came (the DSP input)
    // non-interleaved PortAudio buffers: an array of float pointers
    // (read as int before: wrong on 64-bit, where a pointer is 8 bytes)
    float * const *outBufs = (float * const *)Out;
    float * const *inBufs = (float * const *)In;
    float* pOutRight0 = outBufs[0];
    float* pOutLeft0 = outBufs[1];
    float* pOutRight1 = outBufs[2];
    float* pOutLeft1 = outBufs[3];
    float* pInLeft0 = inBufs[0];
    float* pInRight0 = inBufs[1];
    float* pInLeft1 = inBufs[2];
    float* pInRight1 = inBufs[3];
    float* pOutRight = 0;
    float* pOutLeft = 0;
    float* pInRight = 0;
    float* pInLeft = 0;

    if(pExpSdr->TrxMode != TX)
    {
        pOutLeft  = pOutRight0;
        pOutRight = pOutLeft0;
        pInLeft = pInLeft0;
        pInRight = pInRight0;
        memset(pOutLeft1,0, (int)(sizeof(float)*FrameCount));
        memset(pOutRight1,0,sizeof(float)*FrameCount);
    }
    else
    {
        pOutLeft  = pOutRight1;
        pOutRight = pOutLeft1;
        pInLeft = pInLeft1;
        pInRight = pInRight1;
        memset(pOutLeft0,0,sizeof(float)*FrameCount);
        memset(pOutRight0,0,sizeof(float)*FrameCount);
    }

    float *pTmp;
    if(pExpSdr->bSwapLineOut)
    {
        pTmp = pOutLeft;
        pOutLeft = pOutRight;
        pOutRight = pTmp;
    }
    if(pExpSdr->bSwapLineIn)
    {
        pTmp = pInLeft;
        pInLeft = pInRight;
        pInRight = pTmp;
    }

    if(pExpSdr->CalibrateSoundCard)
    {
        pDsp->SineWave(pInLeft, FrameCount, pExpSdr->PhaseAccumulator, 50);
        pExpSdr->PhaseAccumulator = pDsp->CosineWave(pInRight, FrameCount, pExpSdr->PhaseAccumulator, 50);
        pDsp->AudioCallback(pInLeft, pInRight, pOutLeft1, pOutRight1, FrameCount);
        pDsp->ScaleBuffer(pInLeft , pOutLeft1 , FrameCount, 1.0);
        pDsp->ScaleBuffer(pInRight, pOutRight1, FrameCount, 1.0);
    }
    else
    {
        if(pExpSdr->TrxMode == TX)
        {
            // transmitting: modulation in the TX DSP, TX IQ to the device; the sound card gets
            // the monitor (MON/DUP, see txAudio)
            pExpSdr->txAudio(pInLeft, pInRight, pOutLeft, pOutRight, FrameCount);
            if(pExpSdr->pTci)
                pExpSdr->pTci->rxAudio(pOutLeft, pOutRight, FrameCount);    // TCI: the audio goes on (monitor / silence)
            pExpSdr->rxGlCnt = 0;
        }
        else
        {
            // Micron-TRX: RX IQ comes from the USB device instead of the sound card input
            pExpSdr->pSdrCtrl->readRxIq(pInLeft, pInRight, FrameCount);
            pExpSdr->pMem->readIqBuf(pInLeft, pInRight, FrameCount);

            if(pExpSdr->pTci)
                pExpSdr->pTci->iq(pInLeft, pInRight, FrameCount);           // TCI: the receiver IQ
            if(pExpSdr->pFt)
                pExpSdr->pFt->iq(pInLeft, pInRight, FrameCount);            // FT8 / FT4 / WSPR / JS8 decoders
            memcpy(rxDspInL, pInLeft, qMin<unsigned long>(FrameCount, 8192)*sizeof(float));
            memcpy(rxDspInR, pInRight, qMin<unsigned long>(FrameCount, 8192)*sizeof(float));

            switch(pExpSdr->RxInputSignal)
            {
                case RADIO:
                    pDsp->ScaleBuffer(pInLeft , pInLeft , FrameCount, pExpSdr->LineInGainScale);
                    pDsp->ScaleBuffer(pInRight, pInRight, FrameCount, pExpSdr->LineInGainScale);
                break;
                case SINE:
                    pDsp->SineWave(pInLeft, FrameCount, pExpSdr->PhaseAccumulator, pExpSdr->RxFreqSignal);
                    pExpSdr->PhaseAccumulator = pDsp->CosineWave(pInRight, FrameCount, pExpSdr->PhaseAccumulator, pExpSdr->RxFreqSignal);
                break;
                case SINE_TWO_TONE:
                    double dump;
                    pDsp->SineWave2Tone(pInLeft, FrameCount, pExpSdr->PhaseAccumulator, pExpSdr->PhaseAccumulator2, pExpSdr->RxFreqSignal, 5000, &dump, &dump);
                    pDsp->CosineWave2Tone(pInRight, FrameCount, pExpSdr->PhaseAccumulator, pExpSdr->PhaseAccumulator2, pExpSdr->RxFreqSignal, 5000, &pExpSdr->PhaseAccumulator, &pExpSdr->PhaseAccumulator2);
                break;
                case NOISE:
                    pDsp->Noise(pInLeft, FrameCount);
                    pDsp->Noise(pInRight, FrameCount);
                break;
                case TRIANGLE:
                    pDsp->Triangle(pInLeft, FrameCount, pExpSdr->RxFreqSignal);
                    memcpy(pInRight, pInLeft, FrameCount*sizeof(float));
                break;
                case SAWTOOTH:
                    pDsp->Sawtooth(pInLeft, FrameCount, pExpSdr->RxFreqSignal);
                    memcpy(pInRight, pInLeft, FrameCount*sizeof(float));
                break;
                case SILENCE:
                    pDsp->ClearBuffer(pInLeft, FrameCount);
                    pDsp->ClearBuffer(pInRight, FrameCount);
                break;
                default:
                break;
            }
            if(pExpSdr->rxWaitDevice(FrameCount))
            {
                // just after the TX: the device still transmits (relay, hang) - the receiving
                // DSPs are not fed (their AGC stays as it was), silence
                pExpSdr->rxIdle(FrameCount, false);
                memset(pOutLeft, 0, sizeof(float)*FrameCount);
                memset(pOutRight, 0, sizeof(float)*FrameCount);
            }
            else
            {
                pDsp->AudioCallback(rxDspInL, rxDspInR, pOutLeft, pOutRight, FrameCount);
                pExpSdr->pFdv->rx(pOutLeft, pOutRight, FrameCount);    // FreeDV: the decoded speech
                pExpSdr->mixRx2(pOutLeft, pOutRight, FrameCount);       // second receiver (device RX1)
                pExpSdr->rxFadeIn(pOutLeft, pOutRight, FrameCount);     // after TX: a short fade-in
            }
            pExpSdr->pDspTx->txIdle(FrameCount);    // the transmitter DSP: silence while receiving
            pExpSdr->pVac->writeBuf(pOutLeft, pOutRight, FrameCount);
            if(pExpSdr->pTci)
                pExpSdr->pTci->rxAudio(pOutLeft, pOutRight, FrameCount);    // TCI: the receiver audio
            if(pExpSdr->pFt)
                pExpSdr->pFt->audio(pOutLeft, FrameCount);                  // FT: the receiver audio (check)
            if(pExpSdr->pCwDec)
                pExpSdr->pCwDec->audio(pOutLeft, FrameCount);               // CW decoder (CWD)
            if(pExpSdr->pRttyDec)
                pExpSdr->pRttyDec->audio(pOutLeft, FrameCount);             // RTTY decoder (RTD)
            pExpSdr->codecSpkOut(pOutLeft, pOutRight, FrameCount);         // the codec speaker (its own volume)
            pExpSdr->codecMicDrain(FrameCount);                             // the codec microphone: ring kept level
            {
                // the sound card: its volume; MUTE silences it also when VOL sets the codec
                const double vol = pExpSdr->DspMute ? 0.0 : pExpSdr->Volume;
                pDsp->ScaleBuffer(pOutLeft, pOutLeft, FrameCount, vol);
                pDsp->ScaleBuffer(pOutRight, pOutRight, FrameCount, vol);
            }
            memset(pInLeft,0,sizeof(float)*FrameCount);
            memset(pInRight,0,sizeof(float)*FrameCount);
            pExpSdr->pVac->readBuf(pInLeft, pInRight, FrameCount);
        }
    }
}

void DspCallBack(const void *In, void *Out, unsigned long FrameCount, void *UserData)
{
    MicronSDR *pExpSdr = (MicronSDR*)UserData;
    DspUnit *pDsp = pExpSdr->pDsp;
    static float rxDspInL[8192], rxDspInR[8192];    // the receiver IQ as it came (the DSP input)
    float** ArrayPtr = (float **)Out;
    float* pOutRight;
    float* pOutLeft;
    static int cntTxDel = 0;
    if(!pExpSdr->bSwapLineOut)
    {
        pOutLeft = (float *)(ArrayPtr[0]);
        pOutRight = (float *)(ArrayPtr[1]);
    }
    else
    {
        pOutLeft = (float *)(ArrayPtr[1]);
        pOutRight = (float *)(ArrayPtr[0]);
    }
    ArrayPtr = (float **)In;
    float* pInLeft;
    float* pInRight;

    if(!pExpSdr->bSwapLineIn)
    {
        pInLeft = (float *)(ArrayPtr[0]);
        pInRight = (float *)(ArrayPtr[1]);
    }
    else
    {
        pInLeft = (float *)(ArrayPtr[1]);
        pInRight = (float *)(ArrayPtr[0]);
    }
    if(pExpSdr->CalibrateSoundCard)
    {
        pDsp->SineWave(pInLeft, FrameCount, pExpSdr->PhaseAccumulator, 50);
        pExpSdr->PhaseAccumulator = pDsp->CosineWave(pInRight, FrameCount, pExpSdr->PhaseAccumulator, 50);
        pDsp->AudioCallback(pInLeft, pInRight, pOutLeft, pOutRight, FrameCount);
        pDsp->ScaleBuffer(pInLeft , pOutLeft , FrameCount, 1.0);
        pDsp->ScaleBuffer(pInRight, pOutRight, FrameCount, 1.0);
    }
    else
    {
        if(pExpSdr->TrxMode == TX)
        {
            // transmitting: modulation in the TX DSP, TX IQ to the device; the sound card gets
            // the monitor (MON/DUP, see txAudio)
            pExpSdr->txAudio(pInLeft, pInRight, pOutLeft, pOutRight, FrameCount);
            if(pExpSdr->pTci)
                pExpSdr->pTci->rxAudio(pOutLeft, pOutRight, FrameCount);    // TCI: the audio goes on (monitor / silence)
            pExpSdr->rxGlCnt = 0;
        }
        else
        {
            // Micron-TRX: RX IQ comes from the USB device instead of the sound card input.
            // "Swap line in" (hidden now) must not swap the device I/Q: undo the pointer swap.
            if(!pExpSdr->bSwapLineIn)
                pExpSdr->pSdrCtrl->readRxIq(pInLeft, pInRight, FrameCount);
            else
                pExpSdr->pSdrCtrl->readRxIq(pInRight, pInLeft, FrameCount);
            pExpSdr->pMem->readIqBuf(pInLeft, pInRight, FrameCount);
            if(pExpSdr->calCapturing)
                pExpSdr->calStore(pInLeft, pInRight, FrameCount);  // frequency calibration
#if OWN_LEVEL_CALC
            pExpSdr->rxSpecStore(0, pInLeft, pInRight, FrameCount);     // S-meter (receiver IQ, dBFS)
#endif

            if(pExpSdr->pTci)
                pExpSdr->pTci->iq(pInLeft, pInRight, FrameCount);           // TCI: the receiver IQ
            if(pExpSdr->pFt)
                pExpSdr->pFt->iq(pInLeft, pInRight, FrameCount);            // FT8 / FT4 / WSPR / JS8 decoders
            memcpy(rxDspInL, pInLeft, qMin<unsigned long>(FrameCount, 8192)*sizeof(float));
            memcpy(rxDspInR, pInRight, qMin<unsigned long>(FrameCount, 8192)*sizeof(float));

            switch(pExpSdr->RxInputSignal)
            {
                case RADIO:
                    pDsp->ScaleBuffer(pInLeft , pInLeft , FrameCount, pExpSdr->LineInGainScale);
                    pDsp->ScaleBuffer(pInRight, pInRight, FrameCount, pExpSdr->LineInGainScale);
                break;
                case SINE:
                    pDsp->SineWave(pInLeft, FrameCount, pExpSdr->PhaseAccumulator, pExpSdr->RxFreqSignal);
                    pExpSdr->PhaseAccumulator = pDsp->CosineWave(pInRight, FrameCount, pExpSdr->PhaseAccumulator, pExpSdr->RxFreqSignal);
                break;
                case SINE_TWO_TONE:
                    double dump;
                    pDsp->SineWave2Tone(pInLeft, FrameCount, pExpSdr->PhaseAccumulator, pExpSdr->PhaseAccumulator2, pExpSdr->RxFreqSignal, 5000, &dump, &dump);
                    pDsp->CosineWave2Tone(pInRight, FrameCount, pExpSdr->PhaseAccumulator, pExpSdr->PhaseAccumulator2, pExpSdr->RxFreqSignal, 5000, &pExpSdr->PhaseAccumulator, &pExpSdr->PhaseAccumulator2);
                break;
                case NOISE:
                    pDsp->Noise(pInLeft, FrameCount);
                    pDsp->Noise(pInRight, FrameCount);
                break;
                case TRIANGLE:
                    pDsp->Triangle(pInLeft, FrameCount, pExpSdr->RxFreqSignal);
                    memcpy(pInRight, pInLeft, FrameCount*sizeof(float));
                break;
                case SAWTOOTH:
                    pDsp->Sawtooth(pInLeft, FrameCount, pExpSdr->RxFreqSignal);
                    memcpy(pInRight, pInLeft, FrameCount*sizeof(float));
                break;
                case SILENCE:
                    pDsp->ClearBuffer(pInLeft, FrameCount);
                    pDsp->ClearBuffer(pInRight, FrameCount);
                break;
                default:
                break;
            }
            if(pExpSdr->rxWaitDevice(FrameCount))
            {
                // just after the TX: the device still transmits (relay, hang) - the receiving
                // DSPs are not fed (their AGC stays as it was), silence
                pExpSdr->rxIdle(FrameCount, false);
                memset(pOutLeft, 0, sizeof(float)*FrameCount);
                memset(pOutRight, 0, sizeof(float)*FrameCount);
            }
            else
            {
                pDsp->AudioCallback(rxDspInL, rxDspInR, pOutLeft, pOutRight, FrameCount);
                pExpSdr->pFdv->rx(pOutLeft, pOutRight, FrameCount);    // FreeDV: the decoded speech
                pExpSdr->mixRx2(pOutLeft, pOutRight, FrameCount);       // second receiver (device RX1)
                pExpSdr->rxFadeIn(pOutLeft, pOutRight, FrameCount);     // after TX: a short fade-in
            }
            pExpSdr->pDspTx->txIdle(FrameCount);    // the transmitter DSP: silence while receiving
            pExpSdr->pVac->writeBuf(pOutLeft, pOutRight, FrameCount);
            if(pExpSdr->pTci)
                pExpSdr->pTci->rxAudio(pOutLeft, pOutRight, FrameCount);    // TCI: the receiver audio
            pExpSdr->pVoiceRec->BufferIO(pOutLeft, pOutRight, FrameCount);
            if(pExpSdr->pFt)
                pExpSdr->pFt->audio(pOutLeft, FrameCount);                  // FT: the receiver audio (check)
            if(pExpSdr->pCwDec)
                pExpSdr->pCwDec->audio(pOutLeft, FrameCount);               // CW decoder (CWD)
            if(pExpSdr->pRttyDec)
                pExpSdr->pRttyDec->audio(pOutLeft, FrameCount);             // RTTY decoder (RTD)
            pExpSdr->codecSpkOut(pOutLeft, pOutRight, FrameCount);         // the codec speaker (its own volume)
            pExpSdr->codecMicDrain(FrameCount);                             // the codec microphone: ring kept level
            {
                // the sound card: its volume; MUTE silences it also when VOL sets the codec
                const double vol = pExpSdr->DspMute ? 0.0 : pExpSdr->Volume;
                pDsp->ScaleBuffer(pOutLeft, pOutLeft, FrameCount, vol);
                pDsp->ScaleBuffer(pOutRight, pOutRight, FrameCount, vol);
            }
            memset(pInLeft,0,sizeof(float)*FrameCount);
            memset(pInRight,0,sizeof(float)*FrameCount);
            pExpSdr->pVac->readBuf(pInLeft, pInRight, FrameCount);
            cntTxDel = 0;
        }
    }
}

void VacCallBack(const void *In, void *Out, unsigned long FrameCount, void *UserData)
{
    MicronSDR	*pExpSdr = (MicronSDR*)UserData;
    pExpSdr->pVac->vacCallBack(In, Out, FrameCount, UserData);
}


MicronSDR::MicronSDR(QWidget *parent) :
    //QMainWindow(parent),
    QWidget(parent),
    ui(new Ui::MicronSDR)

{
    ui->setupUi(this);
    setupButtonStyles();                // before the style sheet: its rules look at the property small
    // the colours: the style sheet of the window (styles/micronsdr.qss) and the tokens {{...}} of
    // the style sheets of the form, from the theme (Theme.h, themes/deep_ocean.json)
    setStyleSheet(Theme::styleSheet(":/styles/micronsdr.qss") + Theme::styleSheet(":/styles/menu.qss"));   // + the menus in the window (v309)
    Theme::applyToWidgetTree(this);
    setupFrameless();
    setupSliderGroup();
    setupBandGroup();
    setupNoiseGroup();
    // once a second: the frequencies of VFO A and VFO B to the grid of the step (v307)
    {
        QTimer *snap = new QTimer(this);
        connect(snap, &QTimer::timeout, this, &MicronSDR::snapFreqToStep);
        snap->start(1000);
    }

    IsUtcTime = false;
    EqTxOn 	 = true;
    EqRxOn 	 = false;
    EqTxMode = false;
    Volume = 1.0;
    for(int i = 0; i < 5; i++)
        CalibrateLevel[i] = 0;
    CalibrateFreq = 1.0;
    FreqNum = 1600000;
    saveVfoA = FreqNum;
    CurrentBandIndex = 0;
    panTxScale = 1.0;
    for(int iBand = 0; iBand < NUM_BANDS; iBand++)
    {
        OptBands[iBand].CurrentModeIndex = 0;
        OptBands[iBand].Pitch = 750;
        OptBands[iBand].Volume = 100;
        OptBands[iBand].RfGain = 0;         // RF slider: 0 dB (the max gain of the AGC)
        for(int iMode = 0; iMode < NUM_MODES; iMode++)
        {
            OptBands[iBand].Mode[iMode].cbPreampIndex = 0;
            OptBands[iBand].Mode[iMode].cbAgcIndex = 0;
            OptBands[iBand].Mode[iMode].BinEnable = false;
            OptBands[iBand].Mode[iMode].NrEnable = false;
            OptBands[iBand].Mode[iMode].AnfEnable = false;
            OptBands[iBand].Mode[iMode].Nb1Enable = false;
            OptBands[iBand].Mode[iMode].Nb2Enable = false;
            OptBands[iBand].Mode[iMode].SqlEnable = false;
            OptBands[iBand].Mode[iMode].SqlValue = 0;
            OptBands[iBand].Mode[iMode].GateEnable = false;
            OptBands[iBand].Mode[iMode].GateValue = 0;
            OptBands[iBand].Mode[iMode].CompEnable = false;
            OptBands[iBand].Mode[iMode].CompValue = 0;
            OptBands[iBand].Mode[iMode].CpdrEnable = false;
            OptBands[iBand].Mode[iMode].CpdrValue = 0;
            OptBands[iBand].Mode[iMode].FilterIndex = 4;
        }
    }
    FilterPosFreq = 0;
    OptBands[BAND160M].MainFreq = BPF160_START;
    OptBands[BAND80M].MainFreq = BPF80_START;
    OptBands[BAND60M].MainFreq = BPF60_START;
    OptBands[BAND40M].MainFreq = BPF40_START;
    OptBands[BAND30M].MainFreq = BPF30_START;
    OptBands[BAND20M].MainFreq = BPF20_START;
    OptBands[BAND17M].MainFreq = BPF17_START;
    OptBands[BAND15M].MainFreq = BPF15_START;
    OptBands[BAND12M].MainFreq = BPF12_START;
    OptBands[BAND10M].MainFreq = BPF10_START;
    OptBands[BAND6M].MainFreq  = BPF6_START;
    OptBands[BAND2M].MainFreq  = 144000000;
    OptBands[BAND07M].MainFreq = 433000000;
    OptBands[BANDGEN].MainFreq = 1800000;
    Val160= 0.1;
    Val80 = 0.1;
    Val60 = 0.1;
    Val40 = 0.1;
    Val30 = 0.1;
    Val20 = 0.1;
    Val17 = 0.1;
    Val15 = 0.1;
    Val12 = 0.1;
    Val10 = 0.1;
    Val6  = 0.1;
    Val2  = 0.1;
    Val07 = 0.1;
    isStarted = false;
    VacEnable = false;
    timerClickMem.start();
    timerClickMode.start();
    timerClickFilter.start();
    timerChangePanelIF.start();
    timerChangePanelFilterWidth.start();
    timerChangePanelFilterShift.start();
    timerChangePanelFilterLow.start();
    timerChangePanelFilterHigh.start();
    cntSwitchRxTx = 0;
    cntSwitchTxRx = 0;
    CalibrateSoundCard = false;
    PhaseAccumulator = 0;
    PhaseAccumulator2 = 0;
    RxInputSignal = 0;
    RxFreqSignal = 1000;
    TxInputSignal = 0;
    MicScale = 1.0;
    DriveScale = 1.0;
    for(int b = 0; b <= BAND_COUNT; b++)
    {
        driveBand[b] = 40;
        toneBand[b] = 50;
    }
    LineInGainScale = 1.0;
    MicGainScale = 1.0;
    ScaleOutBuffSCard = 1.0;
    bSwapLineIn = false;
    bSwapLineOut = false;
    StateTone = false;
    DspMute = false;
    glitchCoeff = 0;
    UpdatesTimerID = 0;
    savePreamp = 0;
    smeter2mCorr  = 0.0;
    smeter07mCorr = 0.0;
    m_EvtDispatch = 0;
    pCalibrateSC = 0;
    pTimerTxOutKeyer = 0;
    pTimer = 0;
    pOpt = 0;
    pAbout = 0;
    pVoiceRec = 0;
    pDsp = 0;
    pCatManager = 0;
    pTci = 0;
    pFt = 0;
    pFtPanel = 0;
    pJs8Panel = 0;
    ftOn = false;
    ftTuning = false;
    ftGeomChanged = false;
    pSM = 0;
    pModeBut = 0;
    pMem = 0;
    pGraph = 0;
    pSmeter = 0;
#ifdef Q_OS_WIN
    pPanel = 0;
#endif
    Splitter = 0;
    pBandBut = 0;
    pFiltBut = 0;
    pEqBut = 0;
    pMenuPreamp = 0;
    paOn = false;
    twoToneOn = false;
    testSavedMode = -1;
    testSavedFocus = -1;
    calWr = 0;
    calCapturing = false;
    calBusy = false;
    calTestHz = 10000000;
    calOldCoeff = 0.0;
    calPass = 1;
    calOffset1 = calLevel1 = calSnr1 = 0.0;
    cwModeSent = false;
    comKey = false;
#if OWN_LEVEL_CALC
    txMeterPeakSq = 0.0f;
    rxSpecWr[0] = rxSpecWr[1] = 0;
    memset(rxSpecRe, 0, sizeof(rxSpecRe));
    memset(rxSpecIm, 0, sizeof(rxSpecIm));
#endif
    smeterCal = 0.0;
    smeterAvg = true;
    agcOffLevel = 20;                   // not used any more
    rfAcc = 0.0;
    rfFloorLast = 0.0;
    rfN = 0;
    rfWinMs = 0;
    rfMoving = false;
    rfFloorValid = false;
    rfK = 0.0;
    rfKValid = false;
    rfLearnHoldMs = 0;
    rfLastGain = 1000.0f;
    rfLastBw = 0.0;
    for(int k = 0; k < MODE_GROUPS; k++)
        agcGrp[k] = AgcGrp{ 120, -20, 15, false, false };
    agcGrpNow = -1;
    agcGrpLoading = false;
    attComp = false;
    lnaLevel = 10;
    attAuto = false;
    lnaOn = false;
    autoSkip = 0;
    attLastManual = 0;
    autoGain = -30;
    cmdAtt = 30;
    cmdLna = false;
    cmdMs = 0;
    echoTrusted = false;
    autoAcc = 0.0;
    autoN = 0;
    autoWinMs = 0;
    autoMoving = false;
    autoHoldUntilMs = 0;
    autoLastAvg = 0.0;
    autoLastStep = 0;
    autoLowBlock = false;
    autoLowBlockAvg = 0.0;
    smComp = 0.0f;
    smCompPending = 0.0f;
    smCompAtMs = 0;
    smStateAtt = -1;
    smStateLna = false;
    pAgPreamp = 0;
    pMenuAgc = 0;
    pAgAgc = 0;
    pMenuStep = 0;
    pAgStep = 0;
    // tuning memories (see the header): empty; broadcast starts in AM
    for(int b = 0; b < BAND_COUNT; b++)
        clearMem(btnMem[b]);
    for(int i = 0; i < SWL_BANDS; i++)
        clearMem(swlMem[i]);
    for(int k = 0; k < MODE_GROUPS; k++)
        liveStep[k] = -1;
    curZone = -1;
    zoneLastFreq = 0;
    memBusy = false;
    swlOn = false;
    pbSwl = 0;
    layoutGroup = -1;
    pDg0 = 0;
    pDg1 = 0;
    pDg2 = 0;
    pDg3 = 0;
    pDg4 = 0;
    pDg5 = 0;
    pDg6 = 0;
    pDg7 = 0;
    pDg8 = 0;
    pDg9 = 0;
    pPaVac = 0;
    pVac = 0;
    pMnFudTimer = 0;
    pSdrCtrl = 0;
    pVfoB = 0;
    pTxSplitPb = 0;
    pAudThr = 0;
    isGenTx = false;
    pirateTx = false;
    flagLock = 0;
    numBandVfoB = 0;
    vfoBVal[0] = 7100000;
    vfoBVal[1] = 145500000;
    vfoBVal[2] = 433000000;
    sdrMode = LSB;


    m_EvtDispatch = QAbstractEventDispatcher::instance(0);
    pCalibrateSC = new ProgressCalibrate;
    pTimerTxOutKeyer = new QTimer;
    pTimer = new QTimer;
    pOpt = new Options;
    // external control (band outputs): the Micron-TRX has none - the page stays, inactive
    pOpt->ui.chbExtCtrl->setChecked(false);
    pOpt->ui.page_13->setEnabled(false);
    pAbout = new About;
    pVoiceRec = new VoiceRecorder;
    // the DSPs: the receivers (QUISK + WDSP functions) and the transmitter (WDSP TXA channel)
    pDsp = new DspUnit(this, 0, false);
    pDsp2 = new DspUnit(this, 0, false);
    rx2Running = false;
    txSpecWr = 0;
    memset(txSpecRe, 0, sizeof(txSpecRe));
    memset(txSpecIm, 0, sizeof(txSpecIm));
    rxMuteLeft = 0;
    rxRampPos = rxRampLen = 0;
    rxWaitLeft = rxZeroLeft = 0;
    rxGuardLen = 480;
    rxLatencyLen = 0;
    monLimiter = true;
    monLimEnv = 0.0f;
    lbPwrSwr = 0;
    lbSwr = 0;
    statusBar = 0;
    pwrBox = 0;
    pwrSwrTx = false;
    pwrSwrP = pwrSwrS = -1;
    dbgMicRaw = dbgMicGain = dbgTxIq = 0.0f;
    txIqPeakSq = 0.0f;
    dbgTxBlocks = dbgTxTick = 0;
    bandLiveBusy = false;
    monMode = USB;
    monPrevI = monPrevQ = 0.0f;
    monDc = 0.0f;
    modPrevI = modPrevQ = 0.0f;
    modDc = 0.0f;
    txModPeak = 0.0f;
    txBandLow = 100;
    txBandHigh = 2800;
    for(int b = 0; b < BAND_COUNT; b++)
        powerPct[b] = 100;
    txPcReq = false;
    txDevPtt = false;
    txDevIgnore = false;
    txBusy = false;
    txInitiator = TX_BY_NONE;
    rx2LiveValid = false;
    rx2LiveBand = -1;
    rx2Band = -1;
    rx2LastBand = -1;
    txFocusBefore = -1;
    txOnRx2 = false;
    rxFocus = 0;
    rx2BandKey = -1;
    for(int b = 0; b < BAND_COUNT; b++)
        rx2Mem[b] = 0;
    dsp2Opened = false;
    pDspTx = new DspUnit(this, 0, true);
    dspTxOpened = false;
    pCatManager = new CatManager(this, pOpt);
    pTci = new TciServer(this, pOpt, this);
    pSM = new S_Meter;
    pModeBut = new QButtonGroup;
    pMem = new WdgMem(&FreqNum, pModeBut);
    pGraph = new WdgGraph(pOpt);
    pSmeter = new SMeterSDR(pGraph->pGl->pPanOpt->ui.wdgSmeterOpt, ui->wdgSmeter);
#ifdef Q_OS_WIN
    pPanel = new Panel(pOpt->ui.wdgPanel);
#endif
    Splitter = new QSplitter(ui->WdgMainGraph);
    pBandBut = new QButtonGroup;
    pFiltBut = new QButtonGroup;
    pEqBut = new QButtonGroup;
    pMenuPreamp = new QMenu;
    pAgPreamp = new QActionGroup(this);
    pMenuAgc = new QMenu;
    pAgAgc = new QActionGroup(this);
    pMenuStep = new QMenu;
    pAgStep = new QActionGroup(this);


    // the drop-down lists: styles/menu.qss with the colours of the theme (v309; was a grey gradient here)
    const QString qmenu_style = Theme::styleSheet(":/styles/menu.qss");

    pMenuPreamp->setStyleSheet(qmenu_style);
    pMenuAgc->setStyleSheet(qmenu_style);
    pMenuStep->setStyleSheet(qmenu_style);

    pDg0 = new Didgit(ui->pbDg0);
    pDg1 = new Didgit(ui->pbDg1);
    pDg2 = new Didgit(ui->pbDg2);
    pDg3 = new Didgit(ui->pbDg3);
    pDg4 = new Didgit(ui->pbDg4);
    pDg5 = new Didgit(ui->pbDg5);
    pDg6 = new Didgit(ui->pbDg6);
    pDg7 = new Didgit(ui->pbDg7);
    pDg8 = new Didgit(ui->pbDg8);
    pDg9 = new Didgit(ui->pbDg9);
    pPaVac = new pa19(this);
    pVac = new Vac;
    pMenuFreqUpDown = new QMenu;
    pMenuFreqUpDown->setStyleSheet(qmenu_style);
    pFupDownAct = new QActionGroup(this);
    pMnFudTimer = new QTimer;
    pSdrCtrl = new SdrPlugin(pOpt, DspCallBack, audioCallBack4, this);
    // the TX frequency goes into every UCP with the receiver frequencies (see SdrPlugin)
    pSdrCtrl->txFreqFn = [this]() -> qint64 {
        return (pGraph && pGraph->pGl && pModeBut && pVfoB) ? (qint64)txFreqNow() : 0;
    };
    // Micron-TRX: the receiver offset from the panorama centre is done by the device
    // (RX0 = centre + offset); the DSP oscillator stays at 0.
    pDsp->setHwRxTuning(true);
    connect(pDsp, SIGNAL(rx1OscChanged(double)), pSdrCtrl, SLOT(SetRx1Osc(double)));
    pDsp2->setHwRxTuning(true);
    connect(pDsp2, SIGNAL(rx1OscChanged(double)), pSdrCtrl, SLOT(SetRx2Osc(double)));
    // FFT rate (Panorama options -> Waterfall -> FFT rate): the band scope frame period the
    // device sends, Slow / Normal / Fast = 100 / 50 / 25 ms (UCP byte 41; at the 48 - 192 kHz
    // spans the device is slower); the panorama measures the real period and shows the frames
    // at an even pace. The waterfall speed is the WR slider (Panarama::updateWaterfallRate):
    // the new waterfall glides between the lines, so slower frames still move smoothly.
    // The remote mode: micron-server averages the frames to this period (100 / 50 / 25 ms) and
    // sends only those (the network data rate).
    {
        QComboBox *cbSpeed = pGraph->pGl->pPanOpt->cbWfSpeed;
        auto applySpeed = [this](int i) {
            i = qBound(0, i, 2);
            pSdrCtrl->setRemoteScopeMs(MicronTrx::bs0PeriodMs(i));
            pSdrCtrl->setBs0Period(i);
            pGraph->pGl->setFramePacing(MicronTrx::bs0PeriodMs(i));
        };
        connect(cbSpeed, QOverload<int>::of(&QComboBox::currentIndexChanged), this, applySpeed);
        applySpeed(cbSpeed->currentIndex());
        // the remote mode: the panorama quality (Low / Med / High), changed at once
        connect(pGraph->pGl->pPanOpt->cbRemoteQuality, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this](int i) { pSdrCtrl->setRemoteQuality(i); });
    }
    pVfoB = new Scale(ui->wdgVfoB);
    pTxSplitPb = new QButtonGroup;
    pAudThr = new AudioThread(pDsp);

    ui->WdgLpanel->setFixedHeight(0);
    pTimer->start(21);
    pVoiceRec->open(pOpt->getWaveFilesDirLocationDefault() + "MicronSDR_QuickWave.wav");
    pDsp->Open();
    // pDsp2 is opened when RX2 is switched on for the first time (ensureDsp2)
    pSM->SetDbm(-100);


    pModeBut->addButton(ui->pbLSB, LSB);
    pModeBut->addButton(ui->pbUSB, USB);
    // DSB removed: no button (OnChangeMode turns a DSB from old settings into AM)
    ui->pbDSB->hide();
    pModeBut->addButton(ui->pbAM, AM);
    pModeBut->addButton(ui->pbSAM, SAM);
    pModeBut->addButton(ui->pbFMN, FMN);
    pModeBut->addButton(ui->pbCWL, CWL);
    pModeBut->addButton(ui->pbCWU, CWU);
    // one CW button: CWU; CWL only as the reverse of it (right click on CW: its menu) - the
    // transmission and the filter are the same, only the direction of the tone differs. Both
    // buttons stay in the group (the modes of the settings, CAT, TCI), one of them is shown.
    {
        QSettings st(QDir::homePath() + "/MicronSDR/Options.ini", QSettings::IniFormat);
        cwReverse = st.value("OptionsWindow/CwReverse", false).toBool();
    }
    for(QPushButton *b : { ui->pbCWU, ui->pbCWL })
    {
        b->setText("CW");
        b->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(b, &QPushButton::customContextMenuRequested, this, [this](const QPoint &) {
            QMenu m;
            QAction *a = m.addAction("Reverse (CW-R): a higher station gives a lower tone");
            a->setCheckable(true);
            a->setChecked(cwReverse);
            if(m.exec(QCursor::pos()) == a)
                setCwReverse(!cwReverse);
        });
    }
    ui->pbCWU->setToolTip("CW (right click: reverse)");
    ui->pbCWL->setToolTip("CW reverse, CW-R (right click: normal)");
    ui->pbCWU->setVisible(!cwReverse);
    ui->pbCWL->setVisible(cwReverse);
    pModeBut->addButton(ui->pbFDV, FDV);
    pModeBut->addButton(ui->pbDIGL, DIGL);
    pModeBut->addButton(ui->pbDIGU, DIGU);


    pSmeter->resize(ui->wdgSmeter->size());
    Splitter->setOrientation(Qt::Horizontal);
    // the left part: the panorama, under it the CW messages panel (button CWM, opens upwards)
    graphBox = new QWidget;
    {
        QVBoxLayout *gl = new QVBoxLayout(graphBox);
        gl->setContentsMargins(0, 0, 0, 0);
        gl->setSpacing(0);
        gl->addWidget(pGraph, 1);
        pCwSnd = new CwSender;
        pCwSnd->keyFn = [this](bool on) {
            // the sender thread; MicronTrx keys only in CW (UCP 46 = 1)
            macroKey.store(on);
            pSdrCtrl->setCwKey(on || comKey);
        };
        // the CW decoder: its panel right under the panorama (above the CW messages)
        pCwDec = new CwDecoder;
        pCwdPanel = new CwdPanel(pCwDec, graphBox);
        gl->addWidget(pCwdPanel);
        pCwdPanel->setOn(false);
        // the RTTY decoder: its panel under that of the CW decoder
        pRttyDec = new RttyDecoder;
        pRtdPanel = new RtdPanel(pRttyDec, graphBox);
        gl->addWidget(pRtdPanel);
        pRtdPanel->setOn(false);
        // FreeDV: the texts received and sent, while the mode is FDV
        pFdvPanel = new FdvPanel(graphBox);
        gl->addWidget(pFdvPanel);
        pFdvPanel->setOn(false);
        pCwPanel = new CwPanel(pCwSnd, graphBox);
        pCwPanel->canSend = [this]() { return cwSendBlock(); };
        // MOX held while a macro goes out (switched on by the panel only if it was off)
        pCwPanel->txOn = [this]() {
            if(TrxMode == TX && ui->pbMox->isChecked())
            {
                macroMox = false;           // MOX was on already: left as it is after the macro
                return true;
            }
            ui->pbMox->setChecked(true);
            txPcRequest();
            if(TrxMode != TX)
            {
                ui->pbMox->setChecked(false);
                txPcRequest();
                return false;
            }
            macroMox = true;
            return true;
        };
        pCwPanel->txOff = [this]() {
            if(!macroMox)
                return;
            macroMox = false;
            pSdrCtrl->setCwKey(comKey);     // the key up first, then the PTT
            ui->pbMox->setChecked(false);
            txPcRequest();
        };
        gl->addWidget(pCwPanel);
        pCwPanel->hide();
    }
    Splitter->addWidget(graphBox);
    // v357: the arrow up-right over the panorama pops it out into a window of its own (AetherSDR
    // PanadapterStack::floatPanadapter); there it is the arrow back, it docks it
    connect(pGraph->pbPanPopOut, &QPushButton::clicked, this, [this]() { panPopOut(!panWindow); });
    // v359: as AetherSDR (ANAN build 977): the curved arrow pops out and minimizes the main window
    // (v363: beside it in the top row; the cross removed)
    connect(pGraph->pbPanPopOutMin, &QPushButton::clicked, this, [this]() {
        if(panWindow)
            return;
        panPopOut(true);
        QTimer::singleShot(0, this, [this]() { showMinimized(); });
    });
    // The right side panel (button <<, >>): the memory of stations. Its IQ Recorder tab (the
    // time machine) is removed; the panel and its button stay.
    {
        const int iq = pMem->ui.tabWidget->indexOf(pMem->ui.tapIqReq);
        if(iq >= 0)
            pMem->ui.tabWidget->removeTab(iq);
    }
    setupQuickMem();                    // v340: Quick Mem at the top of the panel
    Splitter->addWidget(pMem);
    Splitter->setStretchFactor(0, 1);
    Splitter->setCollapsible(0, false);
    Splitter->setOpaqueResize(false);
    pMem->setMaximumWidth(MEM_PANEL_MAX);   // v396: the panel's width MEM_PANEL_MIN .. MEM_PANEL_MAX
    new MemPanelGrip(Splitter);             // v396: its left edge sizes it


    pBandBut->addButton(ui->pb160M, BAND160M);
    pBandBut->addButton(ui->pb80M, BAND80M);
    pBandBut->addButton(ui->pb40M, BAND40M);
    pBandBut->addButton(ui->pb30M, BAND30M);
    pBandBut->addButton(ui->pb20M, BAND20M);
    pBandBut->addButton(ui->pb17M, BAND17M);
    pBandBut->addButton(ui->pb15M, BAND15M);
    pBandBut->addButton(ui->pb12M, BAND12M);
    pBandBut->addButton(ui->pb10M, BAND10M);
    pBandBut->addButton(ui->pb6M,  BAND6M);
    pBandBut->addButton(ui->pb60M, BAND60M);
    pBandBut->addButton(ui->pb2M,  BAND2M);
    pBandBut->addButton(ui->pb07M, BAND07M);
    pBandBut->addButton(ui->pbGEN, BANDGEN);
    ui->pb07M->setEnabled(false);
    ui->pb2M->setEnabled(false);
    // 6 m, 2 m, 70 cm off the screen; in their place the HF / SWL switch (before GEN)
    ui->pb6M->hide();
    ui->pb2M->hide();
    ui->pb07M->hide();
    for(int i = 0; i < SWL_HF; i++)
        hfBandText[i] = pBandBut->button(BAND160M + i)->text();
    pbSwl = new QPushButton("SWL", this);
    pbSwl->setMinimumSize(ui->pb10M->minimumSize());
    pbSwl->setMaximumSize(ui->pb10M->maximumSize());
    pbSwl->setSizePolicy(ui->pb10M->sizePolicy());
    pbSwl->setToolTip("HF / SWL: the band buttons for the amateur bands or the broadcast bands");
    pbSwl->setCheckable(true);              // lit (green) on a broadcast frequency, see updateBandButtons
    pbSwl->setStyleSheet(Theme::resolve("QPushButton { color: {{color.signal.label.yellow}}; }"));     // always a yellow label
    // SWL mode only: 4 more broadcast buttons (16M 15M 13M 11M) after the 10 shared ones;
    // order: ... 19M, 16M, 15M, 13M, 11M, SWL, GEN
    ui->gridLayout_4->removeWidget(ui->pbGEN);
    for(int i = 0; i < SWL_BANDS - SWL_HF; i++)
    {
        QPushButton *b = new QPushButton(this);
        b->setMinimumSize(ui->pb10M->minimumSize());
        b->setMaximumSize(ui->pb10M->maximumSize());
        b->setSizePolicy(ui->pb10M->sizePolicy());
        b->setCheckable(true);
        b->setStyleSheet(Theme::resolve("QPushButton { color: {{color.signal.label.yellow}}; }"));
        b->hide();
        pbSwlExtra[i] = b;
        pBandBut->addButton(b, SWL_EXTRA_ID + i);
        ui->gridLayout_4->addWidget(b, 0, 10 + i);
    }
    ui->gridLayout_4->addWidget(pbSwl, 0, 10 + SWL_BANDS - SWL_HF);
    ui->gridLayout_4->addWidget(ui->pbGEN, 0, 11 + SWL_BANDS - SWL_HF);
    connect(pbSwl, &QPushButton::clicked, this, [this]() { setSwlMode(!swlOn); });
    setSwlMode(false);

    // Buttons as in the .ui. DSB is gone; after FDV there is an empty place as wide as one
    // mode button (an invisible button that keeps its place), so the row has its 11 places
    // and the .ui widths (500 / 200 px) as before
    {
        QPushButton *gap = new QPushButton(ui->pbFDV->text(), ui->widget_5);
        gap->setObjectName("pbModeGap");
        gap->setMinimumSize(ui->pbFDV->minimumSize());
        gap->setMaximumSize(ui->pbFDV->maximumSize());
        QSizePolicy sp = ui->pbUSB->sizePolicy();
        sp.setRetainSizeWhenHidden(true);
        gap->setSizePolicy(sp);
        gap->setFocusPolicy(Qt::NoFocus);
        ui->gridLayout_3->addWidget(gap, 0, 16);
        gap->hide();
        // the mode buttons: MODE_BTN_W wide, not scaled with the window (FDV: its own fixed
        // width, it has the arrow); the free space goes to the right of the row
        for(QWidget *b : std::initializer_list<QWidget *>{ ui->pbAM, ui->pbSAM, ui->pbLSB, ui->pbUSB,
                                                           ui->pbFMN, ui->pbDIGL, ui->pbDIGU, gap })
        {
            b->setFixedWidth(MODE_BTN_W);
            QSizePolicy p = b->sizePolicy();
            p.setHorizontalPolicy(QSizePolicy::Fixed);
            b->setSizePolicy(p);
        }
        ui->gridLayout_3->setColumnStretch(17, 1);
        ui->gridLayout_3->addItem(new QSpacerItem(0, 0, QSizePolicy::Expanding, QSizePolicy::Minimum), 0, 17);
    }
    // FT8 / FT4 / WSPR and JS8 receiving: their windows (the buttons FTX / JS8 of the bottom bar;
    // the mode is chosen in the window): windows of their own ("MicronSDR FTX Decoder",
    // "MicronSDR JS8 Decoder")
    {
        pFt = new FtUnit(this);
        // FT remote: the level of each period decoded keeps RF on the Noise target (ftLevelLoop)
        connect(pFt, &FtUnit::decoded, this, [this](qint64, int, QVector<FtUnit::Decode>, int ms) { ftLevelLoop(ms); });
        pFtPanel = new FtPanel(pFt, 0);         // a top level window (its own taskbar entry, deleted in the destructor)
        pFtPanel->setWindowIcon(windowIcon());
        pFtPanel->hide();
        pJs8Panel = new Js8Panel(pFt, 0);       // a top level window too (deleted in the destructor)
        pJs8Panel->setWindowIcon(windowIcon());
        pJs8Panel->hide();
        connect(pFtPanel, &FtPanel::tuneRequest, this, [this](qint64 f) { if(!ftJs8) ftTune(f); });
        connect(pFtPanel, &FtPanel::modeChanged, this, [this](int m) { ftModeUi(m); });
        connect(pFtPanel, &FtPanel::closed, this, [this]() { if(ftOn && !ftJs8) ftExit(); });
        // the waterfall of FTX: a strip at the bottom of the panorama (its height: the scale dragged)
        pGraph->setBottomWidget(pFtPanel->waterfall());
        connect(pFtPanel->waterfall(), &FtWaterfall::heightRequested, this, [this](int h) { pGraph->setBottomHeight(h); });
        // v416 (AetherSDR's FTX view, builds 1131, 1164): the panorama hidden while FT8 / FT4 / WSPR
        // is on, the waterfall on top (4 periods), the map of the stations heard under it
        {
            auto *map = new FtxMap::FtxMapView;
            FtxMap::FtxMapView::Source src;
            QPointer<FtPanel> p(pFtPanel);
            src.stations = [p](int maxAgeSec) { return p ? p->mapStations(maxAgeSec) : QVector<FtxMapStation>(); };
            src.home = [p](double &lat, double &lon, QString &label) { return p && p->mapHome(lat, lon, label); };
            src.call = [p](const QString &call) { if(p) p->callStationByCall(call); };
            src.miles = [p]() { return p && p->milesShown(); };
            src.band = [p]() { return p ? FtLog::band(p->dialHz()) : QString(); };
            src.mode = [p]() { return p ? QString::fromLatin1(FtUnit::modeName(p->mode())) : QString(); };
            map->setSource(src);
            connect(pFtPanel, &FtPanel::stationsChanged, map, &FtxMap::FtxMapView::refresh);
            pGraph->setFtxMap(map);
        }
        // the transmitter of FTX: MOX on / off at its times (the audio: txAudio)
        connect(pFtPanel, &FtPanel::pttRequest, this, [this](bool on) { ftPtt(on); });
        // remote: a new message for the same period, Halt TX - to the transmitter of the server
        connect(pFtPanel, &FtPanel::txRearmed, this, [this]() { if(ftTxOn && ftRemoteTx()) ftRemoteArm(); });
        connect(pFtPanel, &FtPanel::txHalted, this, [this]() {
            if(pSdrCtrl->isRemote() && pSdrCtrl->remoteAccess() != 2 && !ftJs8)
                pSdrCtrl->remoteCommand("ftx_tx:off;");
        });
        connect(pJs8Panel, &Js8Panel::tuneRequest, this, [this](qint64 f) { if(ftJs8) ftTune(f); });
        // the transmitter of JS8: the same way (its audio: txAudio)
        connect(pJs8Panel, &Js8Panel::pttRequest, this, [this](bool on) { ftPtt(on); });
        connect(pJs8Panel, &Js8Panel::closed, this, [this]() { if(ftOn && ftJs8) ftExit(); });
    }
    // the spots of the network on the panorama (Options -> Spots)
    spotsInit();
    // FDV (FreeDV): a split button - the button selects the mode, its arrow the FreeDV mode
    {
        pFdv = new FdvUnit;
        fdvTailing = false;
        fdvTailMs = 0;
        fdvWarned = false;
        fdvHoldPtt = false;
        ui->pbFDV->setSizePolicy(ui->pbUSB->sizePolicy());
        ui->pbFDV->setToolButtonStyle(Qt::ToolButtonTextOnly);
        {
            // as narrow as "FDV": the gap V - arrow as the gap of the left edge - F
            const int pad = 5, arrow = 13;
            ui->pbFDV->setStyleSheet(QString("QToolButton { padding-left: %1px; padding-right: %2px; }"
                                             "QToolButton::menu-button { width: %3px; }")
                                     .arg(pad).arg(pad + arrow).arg(arrow));
            const int w = ui->pbFDV->fontMetrics().horizontalAdvance("FDV") + 2 * pad + arrow + 2;
            ui->pbFDV->setFixedWidth(w);
        }
        pMenuFdv = new QMenu(this);
        pMenuFdv->setStyleSheet(qmenu_style);
        pAgFdv = new QActionGroup(this);
        for(int m = 0; m < FdvUnit::MODES; m++)
        {
            QAction *a = pMenuFdv->addAction(FdvUnit::modeName(m));
            a->setCheckable(true);
            a->setData(m);
            pAgFdv->addAction(a);
        }
        pAgFdv->actions().at(0)->setChecked(true);
        ui->pbFDV->setMenu(pMenuFdv);
        ui->pbFDV->setToolTip("FreeDV: RADE (the mode: the arrow)");
        connect(pAgFdv, &QActionGroup::triggered, this, [this](QAction *a) { fdvSelectMode(a->data().toInt()); });
        fdvTailTimer = new QTimer(this);
        fdvTailTimer->setInterval(20);
        connect(fdvTailTimer, &QTimer::timeout, this, [this]() {
            txUpdate();
            if(!fdvTailing)
                fdvTailTimer->stop();
        });
    }


    pFiltBut->addButton(ui->pbF0, FILTER0);
    pFiltBut->addButton(ui->pbF1, FILTER1);
    pFiltBut->addButton(ui->pbF2, FILTER2);
    pFiltBut->addButton(ui->pbF3, FILTER3);
    pFiltBut->addButton(ui->pbF4, FILTER4);
    pFiltBut->addButton(ui->pbF5, FILTER5);
    pFiltBut->addButton(ui->pbF6, FILTER6);
    pFiltBut->addButton(ui->pbF7, FILTER7);
    pFiltBut->addButton(ui->pbF8, FILTER8);


    pEqBut->addButton(ui->pbEqRx, 0);
    pEqBut->addButton(ui->pbEqTx, 1);
    ui->pbEqRx->setChecked(true);


    // ATT list: the index order stays (0 = -30 dB .. 4 = +10 dB, the device code, 5 = Auto),
    // the menu shows it mirrored (Auto, then +10 dB on top)
    {
        const char *preNames[6] = { "-30dB", "-20dB", "-10dB", " 0dB", "+10dB", "Auto" };
        for(int i = 0; i < 6; i++)
        {
            QAction *a = new QAction(preNames[i], pMenuPreamp);
            a->setCheckable(true);
            pAgPreamp->addAction(a);
            preampActs.append(a);
        }
        preampActs.at(ATT_AUTO_INDEX)->setToolTip("Automatic attenuator: holds the noise floor at the target of\n"
                                                  "Display -> Panorama -> Leveling -> Auto ATT (attenuator 0..31 dB)");
        pMenuPreamp->addAction(preampActs.at(ATT_AUTO_INDEX));
        pMenuPreamp->addSeparator();
        // 0 .. -30 dB; "+10dB" (index 4, the LNA) is not in the menu any more - the LNA has its
        // own button; index 4 of old settings / memories becomes 0 dB + LNA (setAttIndex)
        for(int i = 3; i >= 0; i--)
            pMenuPreamp->addAction(preampActs.at(i));
    }

    preampActs.at(0)->setChecked(true);
    pMenuAgc->addAction("Off");
    pMenuAgc->addAction("Long");
    pMenuAgc->addAction("Slow");
    pMenuAgc->addAction("Med");
    pMenuAgc->addAction("Fast");

    for(int i = 0; i < 5; i++)
    {
        pAgAgc->addAction(pMenuAgc->actions().at(i));
        pMenuAgc->actions().at(i)->setCheckable(true);
    }

    pMenuAgc->actions().at(0)->setChecked(true);
    pMenuStep->addAction("1Hz");
    pMenuStep->addAction("5Hz");
    pMenuStep->addAction("10Hz");
    pMenuStep->addAction("25Hz");
    pMenuStep->addAction("50Hz");
    pMenuStep->addAction("100Hz");
    pMenuStep->addAction("250Hz");
    pMenuStep->addAction("500Hz");
    pMenuStep->addAction("1kHz");
    pMenuStep->addAction("5kHz");
    pMenuStep->addAction("10kHz");
    pMenuStep->addAction("25kHz");
    pMenuStep->addAction("50kHz");
    pMenuStep->addAction("100kHz");
    pMenuStep->addAction("250kHz");
    pMenuStep->addAction("500kHz");
    pMenuStep->addAction("1MHz");
    pMenuStep->addAction("5MHz");
    pMenuStep->addAction("10MHz");
    for(int i = 0; i < 19; i++)
    {
        pAgStep->addAction(pMenuStep->actions().at(i));
        pMenuStep->actions().at(i)->setCheckable(true);
    }
    pMenuStep->actions().at(0)->setChecked(true);
    ui->pbPreamp->setMenu(pMenuPreamp);
    ui->pbAgc->setMenu(pMenuAgc);
    ui->pbStep->setMenu(pMenuStep);

     QFontDatabase::addApplicationFont(":/images/font/DS-DIGI.TTF");

     pDg0->SetFontType("DS-Digital", 24);
     pDg1->SetFontType("DS-Digital", 24);
     pDg2->SetFontType("DS-Digital", 24);
     pDg3->SetFontType("DS-Digital", 36);
     pDg4->SetFontType("DS-Digital", 36);
     pDg5->SetFontType("DS-Digital", 36);
     pDg6->SetFontType("DS-Digital", 36);
     pDg7->SetFontType("DS-Digital", 36);
     pDg8->SetFontType("DS-Digital", 36);
     pDg9->SetFontType("DS-Digital", 36);

     if(!DspUnit::wdsp() || !DspUnit::wdspTx())
     {
         // the receiver works without WDSP (no NB / NR / ANF / EQ), the transmitter does not
         QMessageBox msgBox;
         msgBox.setText(tr("WDSP library not loaded (libwdsp.dll, libfftw3-3.dll):\n%1\n"
                           "The transmitter and the noise functions do not work.").arg(DspUnit::wdspInfo()));
         msgBox.exec();
     }


     pPaVac->open();
     pOpt->ui.cbPaVacDriver->addItems(pPaVac->driverName());
     pOpt->ui.cbPaVacDriver->setCurrentIndex(0);
     pOpt->ui.cbPaVacIn->addItems(pPaVac->inDevName(0));
     pOpt->ui.cbPaVacIn->setCurrentIndex(0);
     pOpt->ui.cbPaVacOut->addItems(pPaVac->outDevName(0));
     pOpt->ui.cbPaVacIn->setCurrentIndex(0);

     pMenuFreqUpDown->addAction(QString::number(FreqNum/1000000.0f, 'f', 6) + " MHz");
     // the list opens under the button by hand, not with QPushButton::setMenu: a button with a
     // menu gets the menu indicator place in Qt 6 (the style sheet did not remove it) and the
     // arrow icon was pushed off the centre of the narrow button; so it is a plain button now,
     // drawn exactly as its neighbours (down / up)
     connect(ui->pbFlist, &QPushButton::clicked, this, [this]() {
         pMenuFreqUpDown->popup(ui->pbFlist->mapToGlobal(QPoint(0, ui->pbFlist->height())));
     });
     pFupDownAct->addAction(pMenuFreqUpDown->actions().at(0));
     pMenuFreqUpDown->actions().at(0)->setCheckable(true);
     pMenuFreqUpDown->actions().at(0)->setChecked(true);

     pTxSplitPb->addButton(ui->pbVfoA, 0);
     pTxSplitPb->addButton(ui->pbVfoB, 1);
     this->resize(600, 400);
     onXvtrxEnable(false);

     DriveScale = ui->slDrive->value()/100.0;
     LineInGainScale = pOpt->ui.sbLineInGain->value()/100.0;
     MicGainScale = qPow(10.0, pOpt->ui.sbMicInGain->value()/20.0);
     pGraph->pGl->GetBandFilter(RxFilterBandLow, RxFilterBandHigh);
     MicScale = DbToValMic(ui->slMic->value());

     OnOptChangeNrVals(0);
     OnOptChangeAgcVals(0);
     OnOptChangeNbsVals(0);
     OnOptChangeAnfVals(0);
     OnOptChangeSampleRate(0);
     SetTxFilter();
     saveDdsFreq = pGraph->pGl->GetDDSFreq();
     saveSampleRate = pOpt->getSampleRate();
     pMem->pIqList->setWaveDir(pOpt->getWaveFilesDirLocation());
     saveFilter = pGraph->pGl->GetFilter();
     saveFiltId = pFiltBut->checkedId();
     saveMode = pModeBut->checkedId();

     connect(pTimer, SIGNAL(timeout()), this, SLOT(OnUpdateDataTime()));
     connect(ui->pbTime, SIGNAL(clicked()), this, SLOT(OnTimeClick()));
     connect(ui->pbSm, SIGNAL(clicked(bool)), this, SLOT(OnShowSM(bool)));
     connect(pModeBut, SIGNAL(idClicked(int)), this, SLOT(OnModeButton(int)));
     // FreeDV texts: the 8 characters (Options -> Tx/Rx -> FreeDV: RADE callsign / the protected
     // text of 1600 / 700D / 700E), the free text (the panel under the panorama, Free text on)
     connect(pOpt->leFdvCall, &QLineEdit::textChanged, this, [this](const QString &t) { pFdv->setCallsign(t); });
     connect(pFdvPanel, &FdvPanel::textEdited, this, [this](QString t) {
         pFdv->setText(t);
         // saved at once (not only at the exit)
         QSettings st(QDir::homePath() + "/MicronSDR/Options.ini", QSettings::IniFormat);
         st.setValue("OptionsWindow/Fdv_Text", t);
     });
     connect(pOpt->chbFdvFreeText, &QCheckBox::toggled, this, [this](bool on) {
         pFdv->setTextMode(!on);            // off: the 8 characters as the reliable text
         fdvUpdate();                       // the panel
     });
     connect(pSM, SIGNAL(ModChange(int)), this, SLOT(OnModeButton(int)));
     connect(pBandBut, SIGNAL(idClicked(int)), this, SLOT(OnChangeBand(int)));
     connect(pSM, SIGNAL(BandChange(int)), this, SLOT(OnChangeBand(int)));
     connect(pFiltBut, SIGNAL(idClicked(int)), this, SLOT(OnChangeFilter(int)));
     connect(pEqBut, SIGNAL(idClicked(int)), this, SLOT(OnEqModeChanged(int)));
     connect(ui->pbEqOn,  SIGNAL(clicked(bool)), this, SLOT(OnEqOn(bool)));
     connect(ui->pbVoicePlay, SIGNAL(toggled(bool)), this, SLOT(OnDspEq(bool)));
     connect(ui->pbVoiceRec, SIGNAL(toggled(bool)), this, SLOT(OnDspEq(bool)));
     connect(ui->slTxEq400, SIGNAL(valueChanged(int)), this, SLOT(OnEqTxChanged(int)));
     connect(ui->slTxEq1k5, SIGNAL(valueChanged(int)), this, SLOT(OnEqTxChanged(int)));
     connect(ui->slTxEq6k,  SIGNAL(valueChanged(int)), this, SLOT(OnEqTxChanged(int)));
     connect(ui->slRxEq400, SIGNAL(valueChanged(int)), this, SLOT(OnEqRxChanged(int)));
     connect(ui->slRxEq1k5, SIGNAL(valueChanged(int)), this, SLOT(OnEqRxChanged(int)));
     connect(ui->slRxEq6k,  SIGNAL(valueChanged(int)), this, SLOT(OnEqRxChanged(int)));
     connect(pMenuPreamp, SIGNAL(triggered(QAction*)), this, SLOT(OnPreampChanged(QAction*)));
     connect(pMenuAgc, SIGNAL(triggered(QAction*)), this, SLOT(OnAgcChanged(QAction*)));
     connect(pMenuStep, SIGNAL(triggered(QAction*)), this, SLOT(OnStepChanged(QAction*)));
     connect(pOpt->ui.pbStartCalibProc,  SIGNAL(clicked()), this, SLOT(OnStartCalibration()));
     // Frequency Calibration: test frequency with spaces between the thousands; Reset = 1.0
     pOpt->ui.sbTestFreq->setLocale(QLocale(QLocale::Russian, QLocale::Russia));   // group separator: space
     pOpt->ui.sbTestFreq->setGroupSeparatorShown(true);
     pOpt->ui.sbTestFreq->setSuffix(" Hz");
     connect(pOpt->ui.pbResetCalib, &QPushButton::clicked, this, [this]() { pOpt->ui.sbColibrFreqNum->setValue(0.0); });
     // the frequency calibration as the error of the reference oscillator of the ADC (76.8 MHz),
     // Hz: every frequency of the device comes from it, so its error moves each frequency by the
     // same part (ppm) - one correction right for every band (the coefficient: refToCoeff)
     pOpt->ui.sbColibrFreqNum->blockSignals(true);
     pOpt->ui.sbColibrFreqNum->setDecimals(1);
     pOpt->ui.sbColibrFreqNum->setRange(-10000.0, 10000.0);
     pOpt->ui.sbColibrFreqNum->setSingleStep(0.5);
     pOpt->ui.sbColibrFreqNum->setValue(0.0);
     pOpt->ui.sbColibrFreqNum->setToolTip(tr("The error of the 76.8 MHz reference oscillator, Hz (+: it runs high).\n"
                                             "Start Calibration measures it on a known carrier."));
     pOpt->ui.sbColibrFreqNum->blockSignals(false);
     pOpt->ui.label_85->setText(tr("Ref. 76.8 MHz, Hz:"));
     pOpt->ui.pbResetCalib->setToolTip(tr("The reference correction back to 0 Hz"));
     // v344: not a toggle button (it stayed lit in the full screen): the arrow tells the state,
     // a click goes in or out
     ui->pbShowFullScreen->setCheckable(false);
     connect(ui->pbShowFullScreen, &QPushButton::clicked, this, [this]() { OnShowFullScreen(!isFullScreen()); });
     connect(ui->pbClose,   SIGNAL(clicked()), this, SLOT(OnClose()));
     connect(ui->pbOptions, SIGNAL(clicked()), this, SLOT(OnOptions()));
     connect(ui->pbAbout,   SIGNAL(clicked()), this, SLOT(OnAbout()));
     connect(ui->pbLpan,    SIGNAL(clicked(bool)), this, SLOT(OnLpanel(bool)));
     connect(ui->pbMemPan,  SIGNAL(clicked(bool)), this, SLOT(OnMemPanel(bool)));
     connect(ui->pbSql,  SIGNAL(clicked(bool)), this, SLOT(OnSql(bool)));
     connect(pSM->ui.pbSql,  SIGNAL(clicked(bool)), this, SLOT(OnSql(bool)));
     connect(ui->pbGate, SIGNAL(clicked(bool)), this, SLOT(OnGate(bool)));
     connect(ui->pbComp, SIGNAL(clicked(bool)), this, SLOT(OnComp(bool)));
     connect(ui->pbCpdr, SIGNAL(clicked(bool)), this, SLOT(OnCpdr(bool)));
     connect(ui->slSql,  SIGNAL(valueChanged(int)), this, SLOT(OnSql(int)));
     connect(ui->slGate, SIGNAL(valueChanged(int)), this, SLOT(OnGate(int)));
     connect(ui->slComp, SIGNAL(valueChanged(int)), this, SLOT(OnComp(int)));
     connect(ui->slCpdr, SIGNAL(valueChanged(int)), this, SLOT(OnCpdr(int)));
     connect(ui->slPitch, SIGNAL(valueChanged(int)), this, SLOT(OnPitch(int)));
     connect(ui->sbPitch, SIGNAL(valueChanged(int)), this, SLOT(OnPitch(int)));
     connect(ui->pbNr, SIGNAL(clicked(bool)), this, SLOT(OnNr(bool)));
     // NR: a split button as FDV - the button switches NR, its arrow the method (v385, after
     // AetherSDR, top to bottom): NNR (the neural NR of WDSP), DFNNR (DeepFilterNet3), NR2 (WDSP
     // EMNR); the right mouse button: the settings of the methods. Global, Options.ini [NR].
     {
         ui->pbNr->setToolButtonStyle(Qt::ToolButtonTextOnly);
         const int pad = 5, arrow = 13;
         ui->pbNr->setStyleSheet(QString("QToolButton { padding-left: %1px; padding-right: %2px; }"
                                         "QToolButton::menu-button { width: %3px; }")
                                 .arg(pad).arg(pad + arrow).arg(arrow));
         ui->pbNr->setFixedWidth(ui->pbNr->fontMetrics().horizontalAdvance("NR") + 2 * pad + arrow + 2);
         pMenuNr = new QMenu(this);
         pMenuNr->setStyleSheet(qmenu_style);
         pMenuNr->setToolTipsVisible(true);
         pAgNr = new QActionGroup(this);
         const char *dfWhy = "";
         DfnrFilter::api(nullptr, &dfWhy);           // deepfilter.dll + its model: here or not
         const struct { int type; const char *tip; } types[] = {
             { NrParams::Nnr,  "The neural noise reduction of WDSP (NR0V)" },
             { NrParams::Dfnr, "DeepFilterNet3: neural noise reduction (40 ms of delay)" },
             { NrParams::Nr2,  "The spectral noise reduction of WDSP (EMNR), as Thetis" } };
         for(const auto &t : types)
         {
             QAction *a = pMenuNr->addAction(NrParams::methodName(t.type));
             a->setCheckable(true);
             a->setData(t.type);
             a->setToolTip(t.tip);
             if(t.type == NrParams::Dfnr && *dfWhy)
             {
                 a->setEnabled(false);
                 a->setToolTip(QString("DFNNR is not available: ") + dfWhy);
             }
             pAgNr->addAction(a);
         }
         ui->pbNr->setMenu(pMenuNr);
         connect(pAgNr, &QActionGroup::triggered, this, [this](QAction *a) {
             setNrType(a->data().toInt());
             QSettings st(QDir::homePath() + "/MicronSDR/Options.ini", QSettings::IniFormat);
             NrParams::saveMethod(st, nrType);
         });
         ui->pbNr->setContextMenuPolicy(Qt::CustomContextMenu);
         connect(ui->pbNr, &QWidget::customContextMenuRequested, this, [this] { showNrSettings(); });
         setNrType(NrParams::Nnr);               // readSettings: the saved one
     }
     connect(ui->pbAnf, SIGNAL(clicked(bool)), this, SLOT(OnAnf(bool)));
     connect(ui->pbLock, SIGNAL(clicked(bool)), this, SLOT(OnLock(bool)));
     connect(ui->pbNb, SIGNAL(clicked(bool)), this, SLOT(OnNb(bool)));
     connect(ui->pbNb2, SIGNAL(clicked(bool)), this, SLOT(OnNb2(bool)));
     connect(ui->pbBin, SIGNAL(clicked(bool)), this, SLOT(OnBin(bool)));
     // 3D panorama (after deskHPSDR): the spectrum history in perspective above the waterfall
     connect(ui->pb3D, &QPushButton::toggled, this, [this](bool on) { pGraph->pGl->set3D(on); });
     // WB: the wideband bandscope window (after AetherSDR) from the second receiver (device RX1)
     connect(ui->pbWB, &QPushButton::clicked, this, [this](bool on) { openWb(on); });
     connect(ui->pbStart, SIGNAL(clicked(bool)), this, SLOT(OnStart(bool)));
     initRemoteButton();                // the remote mode: the orange button right of Start
     // ---- Transmitter (Micron-TRX): MOX / TONE and the device PTT (UCP 42) go through
     // txUpdate() (who started the transmission matters). The old links are off, see TX-LINKS:
     // TX-LINKS 1: connect(ui->pbMox, SIGNAL(clicked(bool)), this, SLOT(OnMox(bool)));
     // TX-LINKS 2: connect(pSdrCtrl, SIGNAL(PttChanged(bool)), this, SLOT(OnMox(bool)));	// CAT PTT, COM-port PTT, panel PTT
     connect(ui->pbMox, &QPushButton::clicked, this, [this](bool on) { onMoxClicked(on); });
     connect(pSdrCtrl, SIGNAL(devicePttChanged(bool)), this, SLOT(onDevicePtt(bool)));
     // connection to the device lost (no data for 3 s): everything stops, back to the starting
     // point; Start opens the device again as the first time
     connect(pSdrCtrl, &SdrPlugin::linkState, this, [this](bool up, QString info) {
         if(!up && ui->pbStart->isChecked())
             OnStart(false);            // TX off, audio and device stopped, Start button up
         setSunSDRState(info);
     });
     connect(pSdrCtrl, SIGNAL(Start(bool)), this, SLOT(OnStart(bool)));
     // Options -> Firmware: the bootloader needs the device alone
     // Options -> Firmware -> Logo: over the open connection of the receiver when there is one
     pOpt->fwLoader->setPacketSender([this](const QByteArray &p) { return pSdrCtrl->sendPacket(p); });
     connect(pOpt->fwLoader, &FwLoader::releaseDevice, this, [this]() {
         if(ui->pbStart->isChecked())
             OnStart(false);            // TX off, audio and device stopped
         pSdrCtrl->closeDevice();       // USB connection closed
         qDebug() << "MicronSDR: device released for the bootloader";
     });

     connect(pSdrCtrl, SIGNAL(ChangeMode(int)), this, SLOT(OnChangeMode(int)));
     connect(pSdrCtrl, SIGNAL(TuneChanged(long)), this, SLOT(OnNewTune(long)));
     connect(pSdrCtrl, SIGNAL(DDSChanged(long)), this, SLOT(OnNewDDS(long)));
     connect(this, SIGNAL(TuneChanged(int)), pSdrCtrl, SLOT(OnTuneChanged(int)));
     connect(this, SIGNAL(ModeChanged(int)), pSdrCtrl, SLOT(OnModeChanged(int)));
     connect(this, SIGNAL(SoundCardSampleRateChanged(int)), pSdrCtrl, SLOT(SoundCardSampleRateChanged(int)));
     connect(pCatManager, SIGNAL(PttChanged(bool)),  pSdrCtrl, SIGNAL(PttChanged(bool)));
     connect(pOpt, SIGNAL(PttChanged(bool)), this, SLOT(onComPtt(bool)), Qt::QueuedConnection);
     // TX-LINKS 3: connect(pCwMacro,  SIGNAL(trxChanged(bool)), this, SLOT(OnMox(bool)));	// CW macros
     connect(ui->pbMute, SIGNAL(clicked(bool)), this, SLOT(OnMute(bool)));
     connect(pSM->ui.pbMute, SIGNAL(clicked(bool)), this, SLOT(OnMute(bool)));
     // VOL sets the sound card or the codec speaker (right click on VOL, see setVolTarget)
     connect(ui->slVol, &QAbstractSlider::valueChanged, this, [this](int v) { onVolSlider(v); });
     ui->slMonVol->setMinimum(0);           // 0: the monitor silent (the .ui had 1 = -40 dB, still heard)
     connect(ui->slMonVol, SIGNAL(valueChanged(int)), this, SLOT(OnMonVolume(int)));
     connect(pSM->ui.slVolume, &QAbstractSlider::valueChanged, this, [this](int v) { onVolSlider(v); });
     {
         // a left click on VOL: what the slider sets (the sound card or the codec speaker)
         ui->label->setCursor(Qt::PointingHandCursor);
         ui->label->installEventFilter(new LeftClickWatcher(ui->label, [this]() {
             QMenu m;
             QAction *aCard = m.addAction("VOL: sound card");
             QAction *aCodec = m.addAction("VOL: codec speaker (Micron-TRX)");
             aCard->setCheckable(true);
             aCodec->setCheckable(true);
             aCard->setChecked(!volCodec);
             aCodec->setChecked(volCodec);
             if(!pOpt->chbCodecSpk->isChecked())
             {
                 aCodec->setEnabled(false);
                 aCodec->setText("VOL: codec speaker (off: Options -> SDR -> Audio)");
             }
             QAction *a = m.exec(QCursor::pos());
             if(a == aCard)
                 setVolTarget(false);
             else if(a == aCodec)
                 setVolTarget(true);
         }));
     }
     // the Drive slider: Drive or the TONE level (left click on its label, as VOL)
     ui->label_7->setCursor(Qt::PointingHandCursor);    // (a menu there, as VOL)
     ui->label_7->installEventFilter(new LeftClickWatcher(ui->label_7, [this]() {
         QMenu m;
         QAction *aD = m.addAction("Drive: every transmission except TONE (2 TONE too)");
         QAction *aT = m.addAction("Tone: the level of TONE");
         aD->setCheckable(true);
         aT->setCheckable(true);
         aD->setChecked(!driveTone);
         aT->setChecked(driveTone);
         QAction *a = m.exec(QCursor::pos());
         if(a == aD)
             setDriveTarget(false);
         else if(a == aT)
             setDriveTarget(true);
     }));
     // the hand over VOL and Drive (after their click watchers: it sees the press first and is off
     // while the menu is open)
     for(QLabel *l : { ui->label, ui->label_7 })
     {
         l->setMouseTracking(true);
         l->installEventFilter(new HandCursorWatcher(l));
     }
     // the audio codec of Micron-TRX (Options -> SDR -> Audio)
     connect(pOpt->sbCodecTrim, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { sendCodecVolume(); });
     for(QCheckBox *c : { pOpt->chbCodecMic, pOpt->chbCodecSpk, pOpt->chbCodecBoost })
         connect(c, &QCheckBox::toggled, this, [this](bool) { applyCodec(); });
     connect(pOpt->chbCodecLoop, &QCheckBox::toggled, this, [this](bool on) { pSdrCtrl->setCodecLoopback(on); });
     connect(pOpt->chbCodecDacR, &QCheckBox::toggled, this, [this](bool on) { pSdrCtrl->setCodecDacRight(on); });
     // RF slider: the AGC input, 0 dB (right, the max gain of Options -> DSP -> AGC) .. -60 dB
     ui->slAgc->setRange(RF_ATT_MIN, 0);
     ui->slAgc->setSingleStep(1);
     ui->slAgc->setPageStep(6);
     ui->slAgc->setValue(0);
     ui->slAgc->setToolTip("RF: the input of the AGC, 0 .. -60 dB. Right end = the max gain (Options -> DSP -> AGC).\n"
                           "Noisy band: turn left until the noise is quiet again and the signals stand above it.");
     attachSliderValueLabel(ui->slAgc, ui->label_2, " dB");
     connect(ui->slAgc, &QSlider::valueChanged, this, [this](int v) { onRfSlider(v); });
     connect(pOpt->sbQAgcMax, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { storeAgcGroup(); applyRfGain(); });
     // the AGC settings of Options belong to the mode group on now
     connect(pOpt->sbQAgcNoise, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { storeAgcGroup(); });
     connect(pOpt->sbAgcLookMs, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { storeAgcGroup(); });
     connect(pOpt->chbQAgcAutoRf, &QCheckBox::toggled, this, [this](bool) { storeAgcGroup(); });
     connect(pOpt->chbQAgcNormNoise, &QCheckBox::toggled, this, [this](bool) { storeAgcGroup(); });
     // Drive 0..99 (% of the transmitter level), the value is shown on its label on hover
     ui->slDrive->setRange(0, 99);
     attachSliderValueLabel(ui->slDrive, ui->label_7, "%");
     // VOL / CDC: the value on hover too (the receiver and the monitor slider share the label)
     attachSliderValueLabel(ui->slVol, ui->label, "%");
     attachSliderValueLabel(ui->slMonVol, ui->label, "%");
     // MIC (0 .. 70 dB of gain): the value on hover as % of its range
     ui->lbMic->setProperty("sliderPercent", true);
     attachSliderValueLabel(ui->slMic, ui->lbMic, "%");
     fixSliderLabels();                  // v373: after the value labels set their own minimum
     // TONE / 2 TONE: the Drive of the band as every mode (the Tone level of Options is gone)
     pOpt->ui.slToneLvl->hide();
     pOpt->ui.lbToneLvl->hide();
     connect(pOpt->ui.sbSmeterCal, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double v) { smeterCal = v; });
     connect(pOpt->ui.chbSmeterAvg, &QCheckBox::toggled, this, [this](bool on) { smeterAvg = on; });
     connect(pOpt->ui.chbAttComp, &QCheckBox::toggled, this, [this](bool on) { attComp = on; attTargetOnScale(); });
     connect(pGraph->pGl->pPanOpt->sbAutoAttTarget, QOverload<int>::of(&QSpinBox::valueChanged), this,
             [this](int) { attTargetOnScale(); });
     connect(pOpt->ui.sbLnaLevel, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int v) { lnaLevel = v; attTargetOnScale(); });
     // LNA button (UCP 36), kept per band like the ATT
     connect(ui->pbLna, &QPushButton::toggled, this, [this](bool on) { setLna(on); });
     connect(ui->slDrive, SIGNAL(valueChanged(int)), this, SLOT(OnDrive(int)));
     connect(ui->slMic, SIGNAL(valueChanged(int)), this, SLOT(OnMic(int)));
     connect(pDg0, SIGNAL(Incr()), this, SLOT(HighDig0()));
     connect(pDg1, SIGNAL(Incr()), this, SLOT(HighDig1()));
     connect(pDg2, SIGNAL(Incr()), this, SLOT(HighDig2()));
     connect(pDg3, SIGNAL(Incr()), this, SLOT(HighDig3()));
     connect(pDg4, SIGNAL(Incr()), this, SLOT(HighDig4()));
     connect(pDg5, SIGNAL(Incr()), this, SLOT(HighDig5()));
     connect(pDg6, SIGNAL(Incr()), this, SLOT(HighDig6()));
     connect(pDg7, SIGNAL(Incr()), this, SLOT(HighDig7()));
     connect(pDg8, SIGNAL(Incr()), this, SLOT(HighDig8()));
     connect(pDg9, SIGNAL(Incr()), this, SLOT(HighDig9()));
     connect(pDg0, SIGNAL(Decr()), this, SLOT(LowDig0()));
     connect(pDg1, SIGNAL(Decr()), this, SLOT(LowDig1()));
     connect(pDg2, SIGNAL(Decr()), this, SLOT(LowDig2()));
     connect(pDg3, SIGNAL(Decr()), this, SLOT(LowDig3()));
     connect(pDg4, SIGNAL(Decr()), this, SLOT(LowDig4()));
     connect(pDg5, SIGNAL(Decr()), this, SLOT(LowDig5()));
     connect(pDg6, SIGNAL(Decr()), this, SLOT(LowDig6()));
     connect(pDg7, SIGNAL(Decr()), this, SLOT(LowDig7()));
     connect(pDg8, SIGNAL(Decr()), this, SLOT(LowDig8()));
     connect(pDg9, SIGNAL(Decr()), this, SLOT(LowDig9()));
     connect(ui->sbCwDelay, SIGNAL(valueChanged(int)), this, SLOT(onBreakInDelay(int)));
     connect(ui->chbBreakIn, SIGNAL(stateChanged(int)), this, SLOT(onBreakIn(int)));
     connect(ui->sbSWSpeed, SIGNAL(valueChanged(int)), this, SLOT(onCwSpeed(int)));
     connect(ui->sbSWSpeed, SIGNAL(valueChanged(int)), ui->slSpeed, SLOT(setValue(int)));
     connect(ui->slSpeed, SIGNAL(valueChanged(int)), ui->sbSWSpeed, SLOT(setValue(int)));
     // Keyer of the device (Options -> Keyer, UCP 50..57, 59). The CW speed of the main window is
     // the keyer speed, its delay the hang time (both kept equal to the Keyer page)
     ui->sbSWSpeed->setRange(10, 63);
     ui->slSpeed->setRange(10, 63);
     // CW: no Speed slider at the top right (the speed: Options -> Keyer); the widgets stay
     // (hidden) as they carry the value
     ui->label_20->hide();
     ui->slSpeed->hide();
     ui->sbSWSpeed->hide();
     ui->sbCwDelay->setRange(10, 1000);
     ui->sbCwDelay->setSingleStep(10);
     ui->chbBreakIn->hide();            // the device always works with break-in (hang time)
     connect(pOpt->ui.sbKeyerSpeed, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int v) { ui->sbSWSpeed->setValue(v); sendKeyer(); });
     connect(pOpt->ui.sbHangTime, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int v) { ui->sbCwDelay->setValue(v); sendKeyer(); });
     connect(pOpt->ui.cbKeyerMode, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) { sendKeyer(); });
     connect(pOpt->ui.sbKeyerWeight, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { sendKeyer(); });
     // side tone level: the value after its name (no hover display)
     connect(pOpt->ui.slSideToneLevel, &QSlider::valueChanged, this, [this](int v) {
         pOpt->ui.lbSideToneLevel->setText(QString("Side tone level: %1%").arg(v));
         sendKeyer();
     });
     connect(pOpt->ui.sbSideToneFreq, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { sendKeyer(); });
     connect(pOpt->ui.chbPaddleSwap, &QCheckBox::toggled, this, [this](bool) { sendKeyer(); });
     connect(pOpt->ui.chbAutoSpace, &QCheckBox::toggled, this, [this](bool) { sendKeyer(); });
     connect(pOpt->ui.chbCwDemo, &QCheckBox::toggled, this, [this](bool) { sendKeyer(); });
     // DUP switched during a transmission: the panorama follows
     connect(ui->pbDup, &QPushButton::clicked, this, [this](bool) {
         if(TrxMode == TX) { monitorFilter(true); txSpectrumView(true); if(!txSpectrumShown()) pGraph->pGl->txDupLevelsOn(); }
     });
     connect(pOpt->ui.sbTxCarrier, SIGNAL(valueChanged(int)), this, SLOT(OnAmCarrier(int)));
     connect(pOpt->ui.pbDefault, SIGNAL(clicked()), this, SLOT(defaultSettings()));
     // no Apply button: the settings work at once; OK writes them to the files as well
     connect(pOpt->ui.pbOK, SIGNAL(clicked()), this, SLOT(onOptionsApply()));
     connect(pGraph->pGl, SIGNAL(ChangeCentrFreq(int)), this, SLOT(OnChangeMainFreq(int)));
     connect(pMem, SIGNAL(FreqMem(int, int)), this, SLOT(OnChangeMainFreqWithWdgMem(int, int)));
     connect(pGraph->pGl, SIGNAL(ChangeFilterLowFreq(int)), this, SLOT(OnChangeLowFilterFreq(int)));
     connect(pGraph->pGl, SIGNAL(ChangeFilterHighFreq(int)), this, SLOT(OnChangeHighFilterFreq(int)));
     connect(ui->pbFup, SIGNAL(clicked()), this, SLOT(OnMnNext()));
     connect(ui->pbFdown, SIGNAL(clicked()), this, SLOT(OnMnPrev()));
     connect(pOpt, SIGNAL(driverVacChanged(int)), this, SLOT(onPaVacDriverChanged(int)));
     connect(pMenuFreqUpDown, SIGNAL(triggered(QAction*)), this, SLOT(OnMenuFreqUpDownChanged(QAction*)));
     connect(pMnFudTimer, SIGNAL(timeout()), this, SLOT(OnMnFudTimeout()));
     connect(pSdrCtrl, SIGNAL(sunsdrConnectInfo(QString)), this, SLOT(setSunSDRState(QString)));
     connect(pTxSplitPb, SIGNAL(idClicked(int)), this, SLOT(OnSwitchVfo(int)));
     connect(ui->pbSplit, SIGNAL(clicked(bool)), this, SLOT(OnSplit(bool)));
     connect(ui->pbAtoB, SIGNAL(clicked()), this, SLOT(OnAtoB()));
     connect(ui->pbAfromB, SIGNAL(clicked()), this, SLOT(OnAfromB()));
     connect(ui->pbAswapB, SIGNAL(clicked()), this, SLOT(OnAswapB()));
     connect(ui->pbRx2, SIGNAL(clicked(bool)), this, SLOT(OnRx2(bool)));
     connect(pGraph->pGl, SIGNAL(IsOnFilter2(bool)), this, SLOT(OnFilter2Hide(bool)));
     connect(ui->slRx1Vol, SIGNAL(valueChanged(int)), pDsp, SLOT(SetRx1Volume(int)));
     connect(ui->slRx2Vol, &QSlider::valueChanged, this, [this](int v) { if(dsp2Opened) pDsp2->SetRx1Volume(v); });
     connect(ui->slRx1Bal, SIGNAL(valueChanged(int)), pDsp, SLOT(SetRx1Balance(int)));
     connect(ui->slRx2Bal, &QSlider::valueChanged, this, [this](int v) { if(dsp2Opened) pDsp2->SetRx1Balance(v); });
     connect(ui->pbBal1, SIGNAL(clicked()), this, SLOT(OnBal1()));
     connect(ui->pbBal2, SIGNAL(clicked()), this, SLOT(OnBal2()));
     connect(pGraph->pGl, SIGNAL(ChangeFilterFreq2(int)), this, SLOT(OnChangeFilter2Freq(int)));
     connect(pGraph->pGl, &Panarama::rxFocusRequest, this, [this](int r) { setRxFocus(r); });
     // edges of the RX2 filter: RX2 is the active receiver then (a click on it made it active)
     connect(pGraph->pGl, &Panarama::ChangeFilterLowFreq2, this, [this](int f) { if(rxFocus == 1) OnChangeLowFilterFreq(f); });
     connect(pGraph->pGl, &Panarama::ChangeFilterHighFreq2, this, [this](int f) { if(rxFocus == 1) OnChangeHighFilterFreq(f); });
     connect(pVfoB, SIGNAL(valueChanged(int)), this, SLOT(OnVfoBChanged(int)));
     connect(pOpt->ui.sbColibrFreqNum, SIGNAL(valueChanged(double)), this, SLOT(ChangedCalibrateNum(double)));
     connect(pOpt, SIGNAL(XvtrxEnable(bool)), this, SLOT(onXvtrxEnable(bool)));    onXvtrxEnable(false);
     connect(pOpt->ui.cbXvtrxAntRx, SIGNAL(currentIndexChanged(int)), this, SLOT(onXvAntSwitch(int)));
     connect(pOpt->ui.cbXvtrxAntTx, SIGNAL(currentIndexChanged(int)), this, SLOT(onXvAntSwitch(int)));
     connect(pOpt->ui.sbVhfOsc, SIGNAL(valueChanged(double)), this, SLOT(SetVhfOsc(double)));
     connect(pOpt->ui.sbUhfOsc, SIGNAL(valueChanged(double)), this, SLOT(SetUhfOsc(double)));
     connect(pOpt->ui.sb2mSm, SIGNAL(valueChanged(double)), this, SLOT(onSm2mCorr(double)));
     connect(pOpt->ui.sb07mSm, SIGNAL(valueChanged(double)), this, SLOT(onSm07mCorr(double)));
     connect(pGraph->pGl, SIGNAL(ChangeFilterFreq(int)), this, SLOT(OnChangeFilterFreq(int)));
     connect(pSM, SIGNAL(FreqChange(int)), this, SLOT(OnChangeStationFreq(int)));
#ifdef Q_OS_WIN
     connect(pPanel, SIGNAL(KeyPtt(bool)),  pSdrCtrl, SIGNAL(PttChanged(bool)));
     connect(pPanel, SIGNAL(mainFreq(int)), this, SLOT(ChangeValcoder(int)));
     connect(pPanel, SIGNAL(band(int)), this, SLOT(OnPanChangeBand(int)));
     connect(pPanel, SIGNAL(mode(int)), this, SLOT(OnPanChangeMode(int)));
     connect(pPanel, SIGNAL(filter(int)), this, SLOT(OnPanChangeFilter(int)));
     connect(pPanel, SIGNAL(agc(int)), this, SLOT(OnPanChangeAgc(int)));
     connect(pPanel, SIGNAL(preamp(int)), this, SLOT(OnPanChangePreamp(int)));
     connect(pPanel, SIGNAL(step(int)), this, SLOT(OnPanChangeStep(int)));
     connect(pPanel, SIGNAL(bin()), this, SLOT(OnPanChangeBin()));
     connect(pPanel, SIGNAL(nr()), this, SLOT(OnPanChangeNr()));
     connect(pPanel, SIGNAL(anf()), this, SLOT(OnPanChangeAnf()));
     connect(pPanel, SIGNAL(nb()), this, SLOT(OnPanChangeNb()));
     connect(pPanel, SIGNAL(nb2()), this, SLOT(OnPanChangeNb2()));
     connect(pPanel, SIGNAL(lock()), this, SLOT(OnPanChangeLock()));
     connect(pPanel, SIGNAL(memory(int)), this, SLOT(OnPanChangeMemory(int)));
     connect(pPanel, SIGNAL(sqlOnOff()), this, SLOT(OnPanChangeSqlState()));
     connect(pPanel, SIGNAL(pa()), this, SLOT(OnPanChangePa()));
     connect(pPanel, SIGNAL(station(int)), this, SLOT(OnPanChangeStation(int)));
     connect(pPanel, SIGNAL(mute()), this, SLOT(OnPanChangeMute()));
     connect(pPanel, SIGNAL(power()), this, SLOT(OnPanChangeStart()));
     connect(pPanel, SIGNAL(volume(int)), this, SLOT(OnPanVolume(int)));
     connect(pPanel, SIGNAL(micGain(int)), this, SLOT(OnPanMicGain(int)));
     connect(pPanel, SIGNAL(squelch(int)), this, SLOT(OnPanSquelch(int)));
     connect(pPanel, SIGNAL(filterHigh(int)), this, SLOT(OnPanFilterHigh(int)));
     connect(pPanel, SIGNAL(filterLow(int)), this, SLOT(OnPanFilterLow(int)));
     connect(pPanel, SIGNAL(filterWidth(int)), this, SLOT(OnPanFilterWidth(int)));
     connect(pPanel, SIGNAL(filterShift(int)), this, SLOT(OnPanFilterShift(int)));
     connect(pPanel, SIGNAL(drive(int)), this, SLOT(OnPanDrive(int)));
     connect(pPanel, SIGNAL(ifVal(int)), this, SLOT(OnPanIF(int)));
     connect(pPanel, SIGNAL(rfGain(int)), this, SLOT(OnPanRfGain(int)));
     connect(pPanel, SIGNAL(zoom(int)), this, SLOT(OnPanZoom(int)));
#endif
     connect(pOpt->ui.cbWinType, SIGNAL(currentIndexChanged(int)), this, SLOT(OnOptChangeWindow(int)));
     connect(ui->slSr, SIGNAL(valueChanged(int)), pGraph->pGl, SLOT(SetSpectrRate(int)));
     // SR: 1 off, 2..31 linear steps of 20 ms (up to 600 ms; Panarama::setAveragingStep)
     ui->slSr->setMaximum(31);
     connect(ui->slWr, SIGNAL(valueChanged(int)), pGraph->pGl, SLOT(SetWaterfallRate(int)));
     pGraph->scale()->setRateSlider(ui->slWr);   // v338: a drag on the time scale sets the waterfall speed
     // SR / WR labels show the slider value on hover / while moving (2 digits: WR 1..99)
     ui->slWr->setMaximum(99);
     ui->slWr->setInvertedAppearance(false);   // 1 on the left (slow) .. 99 on the right (fastest)
     attachSliderValueLabel(ui->slSr, ui->label_11);
     // Output power (UCP 48) and SWR (UCP 49): large, in the middle of the free space between the
     // VFO B and the VFO A frequency displays (follows the window size); dim while receiving
     // The two leftmost digits (1 GHz, 100 MHz) of both frequency displays are not used (the
     // receivers work up to 35 MHz): hidden, the displays made narrower by their width
     {
         // VFO A: 8 digits + 2 points in widget_25 (183 px, spacing 1): one place = 17.4 px
         const int dA = 37;
         ui->pbDg9->hide();
         ui->pbDg8->hide();
         QRect g = ui->widget_25->geometry();
         ui->widget_25->setGeometry(g.x(), g.y(), g.width() - dA, g.height());
         for(QWidget *w : { (QWidget *)ui->widget_23, (QWidget *)ui->widget_24, (QWidget *)ui->pbVfoA, (QWidget *)ui->label_6 })
             w->move(w->x() - dA, w->y());
         ui->widget_2->setMinimumWidth(ui->widget_2->minimumWidth() - dA);
         ui->widget_2->setMaximumWidth(ui->widget_2->maximumWidth() - dA);
         // VFO B (Scale): digits at fixed places, pbD9 / pbD8 the two leftmost (17 px each).
         // Only the digit buttons themselves (direct children): each has a ScaleNum inside it
         // (the button that takes the mouse wheel) - moved too, it slid off its digit and the
         // wheel over VFO B did nothing
         const int dB = 34;
         for(QPushButton *b : pVfoB->findChildren<QPushButton *>(QString(), Qt::FindDirectChildrenOnly))
         {
             if(b->objectName() == "pbD9" || b->objectName() == "pbD8")
                 b->hide();
             else
                 b->move(b->x() - dB, b->y());
         }
         int wB = pVfoB->width() - dB;
         pVfoB->setFixedWidth(wB);
         ui->wdgVfoB->setMinimumWidth(wB);
         ui->wdgVfoB->setMaximumWidth(wB);
         ui->wdgVfoB->resize(wB, ui->wdgVfoB->height());
         for(QWidget *w : { (QWidget *)ui->pbVfoB, (QWidget *)ui->label_4 })
             w->move(w->x() - dB, w->y());
     }
     // (two lines in the frequency font: power on top, SWR below; on the frequency panel widget_4,
     // the common parent of both VFO displays, so it can sit in the middle of the gap)
     {
         QFont fp("DS-Digital");
         fp.setPixelSize(26);
         QFont fs("DS-Digital");
         fs.setPixelSize(19);
         pwrBox = new QWidget(ui->widget_4);
         pwrBox->setAttribute(Qt::WA_TransparentForMouseEvents);
         pwrBox->setStyleSheet("QWidget { background: transparent; }");
         lbPwrSwr = new QLabel(pwrBox);          // power
         lbSwr = new QLabel(pwrBox);             // SWR
         lbPwrSwr->setFont(fp);
         lbSwr->setFont(fs);
         // placed by placePwrSwr by the visible height of the glyphs (equal gaps)
         lbPwrSwr->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
         lbSwr->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
         lbPwrSwr->setContentsMargins(0, 0, 0, 0);
         lbSwr->setContentsMargins(0, 0, 0, 0);
         lbPwrSwr->setIndent(0);
         lbSwr->setIndent(0);
         int w = qMax(QFontMetrics(fp).horizontalAdvance("PWR 127 W"), QFontMetrics(fs).horizontalAdvance("SWR 9.9")) + 8;
         pwrBox->setFixedWidth(w);
     }
     // the bottom bar (window size, CPU load, UTC, local date and time); the date / time at the
     // top are not shown any more
     // the S-meter: fixed width (about 2/3 of what it had in a normal window), at the right edge;
     // the VFO B side takes the rest when the window is resized
     ui->widget_11->setMinimumWidth(330);
     ui->widget_11->setMaximumWidth(330);
     statusBar = new MicronStatusBar(this);
     ui->verticalLayout->addWidget(statusBar);
     // the panorama (Splitter) and the S-meter are not in a layout: they follow the size of their
     // places also when only the layout changes (FT / JS8 window on: the left margin, the window
     // itself not wider at the screen edge - before, the panorama stayed wide, its right part cut)
     ui->WdgMainGraph->installEventFilter(new ResizeWatcher(ui->WdgMainGraph, [this]() {
         if(Splitter)
             Splitter->resize(ui->WdgMainGraph->size());
     }));
     ui->widget_16->installEventFilter(new ResizeWatcher(ui->widget_16, [this]() {
         ui->wdgSmeter->resize(ui->widget_16->size());
         if(pSmeter)
             pSmeter->resize(ui->wdgSmeter->size());
     }));
     // the bottom bar, after the CPU load: the digital modes, as the BIN / NR / NB group
     // CW - the CW mode (the button of the mode group, moved here; right click: reverse),
     // CWO - the keyer options, CWM - the CW messages, CWD - the CW decoder, RTD - the RTTY decoder,
     // JS8 - the JS8 window, FTX - the FT8 / FT4 / WSPR window (the mode chosen in it)
     {
         QWidget *box = new QWidget(statusBar);
         QHBoxLayout *hb = new QHBoxLayout(box);
         hb->setContentsMargins(0, 0, 0, 0);
         hb->setSpacing(2);
         auto mk = [&](const QString &text, const QString &tip, bool checkable) {
             QPushButton *b = new QPushButton(text, box);
             b->setFixedSize(BAR_BTN_W, 18);
             b->setFont(ui->pbBin->font());
             b->setSizePolicy(ui->pbBin->sizePolicy());
             b->setFocusPolicy(Qt::NoFocus);
             b->setCheckable(checkable);
             b->setToolTip(tip);
             hb->addWidget(b);
             return b;
         };
         // the CW mode button first (one of the two is shown: CW / CW-R)
         for(QPushButton *b : { ui->pbCWU, ui->pbCWL })
         {
             b->setFixedSize(BAR_BTN_W, 18);
             b->setFont(ui->pbBin->font());
             b->setSizePolicy(ui->pbBin->sizePolicy());
             b->setFocusPolicy(Qt::NoFocus);
             hb->addWidget(b);
         }
         QPushButton *cwo = mk("CWO", "CW options: the keyer (Options -> Keyer)", false);
         QPushButton *cwm = mk("CWM", "CW messages: the macros panel under the panorama (CW only)", true);
         pbCWM = cwm;
         pbCWO = cwo;
         QPushButton *cwd = mk("CWD", "CW decoder: the decoded text under the panorama", true);
         pbCWD = cwd;
         // the order on the bar: CWD, RTD, JS8, FTX
         pbRTD = mk("RTD", "RTTY decoder (DeepRTTY, 45.45 baud / 170 Hz): the decoded text under the panorama", true);
         pbJS8 = mk("JS8", "JS8 (JS8Call) receiving: the window MicronSDR JS8 Decoder", true);
         pbFTX = mk("FTX", "FT8 / FT4 / WSPR receiving: the window MicronSDR FTX Decoder (the mode: in the window)", true);
         // PureSignal: the button switches it, the right click: the attenuator, reset, delay search
         // the PS button: in the MOX group, after MON (the look of MON)
         pbPS = new QPushButton("PS", ui->pbMon->parentWidget());
         pbPS->setCheckable(true);
         pbPS->setMinimumSize(ui->pbMon->minimumSize());
         pbPS->setMaximumSize(ui->pbMon->maximumSize());
         pbPS->setSizePolicy(ui->pbMon->sizePolicy());
         pbPS->setFont(ui->pbMon->font());
         pbPS->setFocusPolicy(ui->pbMon->focusPolicy());
         pbPS->setToolTip("PureSignal (the predistortion of the PA)");
         ui->horizontalLayout_9->insertWidget(ui->horizontalLayout_9->indexOf(ui->pbMon) + 1, pbPS);
         pPs = new PsUnit(pSdrCtrl, pDspTx, this);
         pbPS->setContextMenuPolicy(Qt::CustomContextMenu);
         connect(pbPS, &QPushButton::toggled, this, [this](bool on) {
             pPs->setEnabled(on);
             updatePsButton();
         });
         connect(pbPS, &QPushButton::customContextMenuRequested, this, [this, qmenu_style](const QPoint &) {
             QMenu m;
             m.setStyleSheet(qmenu_style);
             QAction *aWin = m.addAction("PureSignal window ...");
             m.addSeparator();
             QAction *aAuto = m.addAction("Automatic attenuator (the feedback peak at -20 .. -10 dBFS)");
             aAuto->setCheckable(true);
             aAuto->setChecked(psAttAuto);
             QMenu *mAtt = m.addMenu(QString("Attenuator while transmitting: %1 dB").arg(pSdrCtrl->psAttDb()));
             mAtt->setStyleSheet(qmenu_style);
             for(int db = 0; db <= 30; db += 3)
             {
                 QAction *a = mAtt->addAction(QString("%1 dB").arg(db));
                 a->setData(db);
             }
             m.addSeparator();
             QAction *aReset = m.addAction("Reset the correction");
             QAction *aSearch = m.addAction(QString("Search the delay again (D = %1%2)")
                                                .arg(pPs->delay(), 0, 'f', 2)
                                                .arg(pPs->delaySearched() ? ", searched" : ", not searched yet"));
             QAction *r = m.exec(QCursor::pos());
             if(!r)
                 return;
             if(r == aWin)
                 openPsWindow();
             else if(r == aAuto)
             {
                 psAttAuto = aAuto->isChecked();
                 pSdrCtrl->setPsAtt(psAttAuto, pSdrCtrl->psAttDb());
             }
             else if(r == aReset)
                 pPs->resetCorrection();
             else if(r == aSearch)
                 pPs->searchDelay();
             else if(r->data().isValid())
             {
                 psAttAuto = false;             // a fixed attenuator chosen
                 pSdrCtrl->setPsAtt(false, r->data().toInt());
             }
             updatePsButton();
         });
         connect(pPs, &PsUnit::delayFound, this, [this](double d, int c) {
             QSettings st(QDir::homePath() + "/MicronSDR/Options.ini", QSettings::IniFormat);
             st.setValue("OptionsWindow/PS_D", d);
             st.setValue("OptionsWindow/PS_DOk", true);
             st.setValue("OptionsWindow/PS_Conj", c);
         });
         connect(cwd, &QPushButton::toggled, this, [this](bool on) { pCwdPanel->setOn(on); });
         // the decoders RTD, CWD, FTX, JS8 one at a time: a button of this bar (or a mode button,
         // OnModeButton) switches the others off. CWD stays with the CW buttons (CW, CWO, CWM -
         // they are its mode); CWD on: CW on if it is not. By hand only (clicked), not the settings.
         connect(cwd, &QPushButton::clicked, this, [this](bool on) {
             if(!on)
                 return;
             const int old = ftOn ? -1 : slotNow();
             if(old >= 0 && old != SLOT_CW)
                 slotSave(old);
             rtdOff(true);
             if(ftOn)
                 ftExit();
             const int m = pModeBut->checkedId();
             if(m != CWL && m != CWU && TrxMode != TX)
             {
                 OnChangeMode(cwReverse ? CWL : CWU);
                 if(old >= 0)
                     slotLoad(SLOT_CW);         // CWD: the memory of CW
             }
         });
         connect(cwm, &QPushButton::clicked, this, [this](bool) {
             rtdOff(true);
             if(ftOn)
                 ftExit();
         });
         connect(cwo, &QPushButton::clicked, this, [this]() {
             rtdOff(true);
             if(ftOn)
                 ftExit();
         });
         connect(pbRTD, &QPushButton::clicked, this, [this](bool on) {
             if(on && pbCWD->isChecked())
                 pbCWD->setChecked(false);
         });
         connect(pbRTD, &QPushButton::toggled, this, [this](bool on) {
             // a click: the mode memory of the slot left saved (RTD on: of the mode; off: of RTD)
             const bool user = !rtdByCode && !ftOn;
             if(user)
                 slotSave(on ? slotOfMode(pModeBut->checkedId()) : (int)SLOT_RTD);
             if(on && ftOn)
                 ftExit();              // FTX / JS8 off: the receiver is one (RTD takes it to DIGU)
             pRtdPanel->setOn(on);      // on: -> filterChanged -> rtdFilter
             if(!on)
             {
                 rtdLines = false;
                 pGraph->pGl->setRttyMarks(false, 0);
                 rtdRestore(!rtdKeepMode);
                 OnPitch(ui->slPitch->value());     // the click tuning as the mode has it again
             }
             if(user)
                 slotLoad(on ? (int)SLOT_RTD : slotOfMode(pModeBut->checkedId()));
         });
         connect(pRtdPanel, &RtdPanel::filterChanged, this, [this](int c, int w) {
             pGraph->pGl->setRttyMarks(true, c);    // the mark / space lines on the panorama
             rtdLines = true;
             rtdCentre = c;
             rtdFilter(c, w);
             OnPitch(ui->slPitch->value());         // a click on the panorama: the signal to the centre
         });
         connect(cwm, &QPushButton::toggled, this, [this](bool on) {
             pCwPanel->setVisible(on);
             if(!on)
                 pCwSnd->abort();
         });
         statusBar->addTool(box);
         cwButtonsUi();                 // as the mode now (OnChangeMode keeps it)
         connect(cwo, &QPushButton::clicked, this, [this]() {
             const QList<QListWidgetItem *> it = pOpt->ui.LwOptions->findItems("Keyer", Qt::MatchExactly);
             if(!it.isEmpty())
                 pOpt->ui.LwOptions->setCurrentItem(it.first());
             OnOptions();
         });
         connect(pbFTX, &QPushButton::clicked, this, [this](bool on) {
             if(on && pbCWD->isChecked())
                 pbCWD->setChecked(false);
             if(on)
                 ftEnter(pFtPanel->mode());     // FT on, or the FT window instead of JS8
             else
                 ftExit();
         });
         connect(pbJS8, &QPushButton::clicked, this, [this](bool on) {
             if(on && pbCWD->isChecked())
                 pbCWD->setChecked(false);
             if(on)
                 ftEnter(FT_JS8);
             else
                 ftExit();
         });
     }
     ui->lbDate->hide();
     ui->pbTime->hide();
     // Equal gaps in the frequency row at any window width, by the layout itself:
     //   [VFO B] <gap> [PWR/SWR] <gap> [VFO A] <gap> [S-meter]
     // the VFO B area only as wide as its content, three stretches of the same factor
     {
         QHBoxLayout *L = ui->horizontalLayout_5;
         int wB = qMax(ui->pbVfoB->geometry().right(), ui->gridWidget_2->geometry().right()) + 1 + 4;
         ui->widget_12->setFixedWidth(wB);
         int i = L->indexOf(ui->widget_12);
         L->insertStretch(i + 1, 1);
         L->insertWidget(i + 2, pwrBox);
         L->insertStretch(i + 3, 1);
         L->insertStretch(L->indexOf(ui->widget_11), 1);
     }
     pwrBox->installEventFilter(new ResizeWatcher(pwrBox, [this]() { placePwrSwr(); }));
     pwrSwrTx = true;                // forces the first drawing
     updatePwrSwr();
     // SQL / GATE / COMP / CPDR: the button shows the slider value while the mouse is over the
     // slider (the small spin boxes beside them are gone)
     attachSliderValueLabel(ui->slSql, ui->pbSql);
     attachSliderValueLabel(ui->slGate, ui->pbGate);
     attachSliderValueLabel(ui->slComp, ui->pbComp);
     attachSliderValueLabel(ui->slCpdr, ui->pbCpdr);
     attachSliderValueLabel(ui->slWr, ui->label_12);
     connect(pGraph->pGl, SIGNAL(ChangeStepDDS(int)), this, SLOT(ChangeValcoder(int)));
     connect(pGraph->pGl, SIGNAL(ChangeWheelHz(int)), this, SLOT(OnWheelTuneHz(int)));
     connect(pCatManager, SIGNAL(changedIncrDecrVFO_A(int)), this, SLOT(ChangeValcoder(int)));
     // Signal generator: the 2 TONE button (two-tone test signal, like TONE)
     connect(pOpt->ui.pb2Tone, &QPushButton::clicked, this, [this](bool on) { onTwoTone(on); });
     connect(pOpt->ui.sbLineInGain, SIGNAL(valueChanged(int)), this, SLOT(OnLineInGain(int)));
     connect(pOpt->ui.sbMicInGain, SIGNAL(valueChanged(int)), this, SLOT(OnMicInGain(int)));
     // Leveler and ALC (Options -> DSP): the transmitter DSP (WDSP)
     connect(pOpt->ui.chbLevEnable, &QCheckBox::toggled, this, [this](bool) { applyLeveler(); });
     connect(pOpt->ui.chbMonLimiter, &QCheckBox::toggled, this, [this](bool on) { monLimiter = on; });
     connect(pOpt->ui.sbLevMaxGain, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { applyLeveler(); });
     connect(pOpt->ui.sbLevAttak, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { applyLeveler(); });
     connect(pOpt->ui.sbLevHang, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { applyLeveler(); });
     connect(pOpt->ui.cbLevDecay, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { applyLeveler(); });
     connect(pOpt->ui.sbAlcAttak, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { applyLeveler(); });
     connect(pOpt->ui.sbAlcDecay, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { applyLeveler(); });
     connect(pOpt->ui.sbAlcHang, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { applyLeveler(); });
     connect(ui->pbMemUpFreq, SIGNAL(clicked()), this, SLOT(SetMemDownFreq()));
     connect(ui->pbMemDownFreq, SIGNAL(clicked()), this, SLOT(SetMemUpFreq()));
     connect(pOpt->ui.chbSwapLineIn, SIGNAL(stateChanged(int)), this, SLOT(ChangeSwapLineIn(int)));
     connect(pOpt->ui.chbSwapLineOut, SIGNAL(stateChanged(int)), this, SLOT(ChangeSwapLineOut(int)));
     connect(pSM, SIGNAL(Close()), this, SLOT(SMeterClosed()));
     connect(pOpt, SIGNAL(PowerCorrectChanged160(int)), this, SLOT(PowerCorrect160(int)));
     connect(pOpt, SIGNAL(PowerCorrectChanged80(int)), this, SLOT(PowerCorrect80(int)));
     connect(pOpt, SIGNAL(PowerCorrectChanged60(int)), this, SLOT(PowerCorrect60(int)));
     connect(pOpt, SIGNAL(PowerCorrectChanged40(int)), this, SLOT(PowerCorrect40(int)));
     connect(pOpt, SIGNAL(PowerCorrectChanged30(int)), this, SLOT(PowerCorrect30(int)));
     connect(pOpt, SIGNAL(PowerCorrectChanged20(int)), this, SLOT(PowerCorrect20(int)));
     connect(pOpt, SIGNAL(PowerCorrectChanged17(int)), this, SLOT(PowerCorrect17(int)));
     connect(pOpt, SIGNAL(PowerCorrectChanged15(int)), this, SLOT(PowerCorrect15(int)));
     connect(pOpt, SIGNAL(PowerCorrectChanged12(int)), this, SLOT(PowerCorrect12(int)));
     connect(pOpt, SIGNAL(PowerCorrectChanged10(int)), this, SLOT(PowerCorrect10(int)));
     connect(pOpt, SIGNAL(PowerCorrectChanged6(int)), this, SLOT(PowerCorrect6(int)));
     connect(pOpt, SIGNAL(PowerCorrectChanged2(int)), this, SLOT(PowerCorrect2(int)));
     connect(pOpt, SIGNAL(PowerCorrectChanged07(int)), this, SLOT(PowerCorrect07(int)));
     connect(pCalibrateSC, SIGNAL(CloseSignal()), this, SLOT(endCalibrateCard()));
     connect(pSdrCtrl, SIGNAL(AdcChanged(int, int)), this, SLOT(adcMeters(int, int)));
     // Secondary key (COM port, external programs): PTT line = MOX, KEY line = CW key (UCP 47);
     // both work in CW only (onComPtt / onComKey)
     connect(pOpt, SIGNAL(KeyChanged(bool)), this, SLOT(onComKey(bool)), Qt::QueuedConnection);
     connect(pCatManager, SIGNAL(KeyChanged(bool)), this, SLOT(onComKey(bool)));
     connect(pOpt->ui.chbPoliphase, SIGNAL(stateChanged(int)), this, SLOT(OnSetPolyphase(int)));
     connect(pOpt->ui.sbTxInFilterFreqSsb, SIGNAL(valueChanged(int)), this, SLOT(OnSbTxFilterChanged(int)));
     connect(pOpt->ui.sbTxOutFilterFreqSsb, SIGNAL(valueChanged(int)), this, SLOT(OnSbTxFilterChanged(int)));
     connect(pOpt->ui.sbTxInFilterFreqDig, SIGNAL(valueChanged(int)), this, SLOT(OnSbTxFilterChanged(int)));
     connect(pOpt->ui.sbTxOutFilterFreqDig, SIGNAL(valueChanged(int)), this, SLOT(OnSbTxFilterChanged(int)));
     connect(pOpt->ui.sbTxOutFilterFreqAm, SIGNAL(valueChanged(int)), this, SLOT(OnSbTxFilterChanged(int)));
     connect(pOpt->ui.sbTxOutFilterFreqFmn, SIGNAL(valueChanged(int)), this, SLOT(OnSbTxFilterChanged(int)));
     connect(pOpt->ui.sbDigL, SIGNAL(valueChanged(int)), this, SLOT(onChangeDigLSb(int)));
     connect(pOpt->ui.sbDigU, SIGNAL(valueChanged(int)), this, SLOT(onChangeDigUSb(int)));
     connect(pOpt->ui.sbNrDelay, SIGNAL(valueChanged(int)), this, SLOT(OnOptChangeNrVals(int)));
     connect(pOpt->ui.sbNrGain, SIGNAL(valueChanged(int)), this, SLOT(OnOptChangeNrVals(int)));
     connect(pOpt->ui.sbNrLeak, SIGNAL(valueChanged(int)), this, SLOT(OnOptChangeNrVals(int)));
     connect(pOpt->ui.sbNrTaps, SIGNAL(valueChanged(int)), this, SLOT(OnOptChangeNrVals(int)));
     connect(pOpt->ui.sbAgcAttak, SIGNAL(valueChanged(int)), this, SLOT(OnOptChangeAgcVals(int)));
     connect(pOpt->ui.sbAgcDecay, SIGNAL(valueChanged(int)), this, SLOT(OnOptChangeAgcVals(int)));
     connect(pOpt->ui.sbAgcFixGain, SIGNAL(valueChanged(int)), this, SLOT(OnOptChangeAgcVals(int)));
     connect(pOpt->ui.sbAgcGain, SIGNAL(valueChanged(int)), this, SLOT(OnOptChangeAgcVals(int)));
     connect(pOpt->ui.sbAgcHang, SIGNAL(valueChanged(int)), this, SLOT(OnOptChangeAgcVals(int)));
     connect(pOpt->ui.sbAgcHangThresh, SIGNAL(valueChanged(int)), this, SLOT(OnOptChangeAgcVals(int)));
     connect(pOpt->ui.sbNb1Thr, SIGNAL(valueChanged(int)), this, SLOT(OnOptChangeNbsVals(int)));
     connect(pOpt->ui.sbNb2Thr, SIGNAL(valueChanged(int)), this, SLOT(OnOptChangeNbsVals(int)));
     connect(pOpt->ui.sbAnfDelay, SIGNAL(valueChanged(int)), this, SLOT(OnOptChangeAnfVals(int)));
     connect(pOpt->ui.sbAnfGain, SIGNAL(valueChanged(int)), this, SLOT(OnOptChangeAnfVals(int)));
     connect(pOpt->ui.sbAnfLeak, SIGNAL(valueChanged(int)), this, SLOT(OnOptChangeAnfVals(int)));
     connect(pOpt->ui.sbAnfTaps, SIGNAL(valueChanged(int)), this, SLOT(OnOptChangeAnfVals(int)));
     connect(pOpt->ui.cbPaSampleRate, SIGNAL(currentIndexChanged(int)), this, SLOT(OnOptChangeSampleRate(int)));
     connect(pOpt->ui.sbAgcSlope, SIGNAL(valueChanged(int)), this, SLOT(OnOptAgcSlope(int)));
     connect(pOpt->ui.sbAgcAttak, SIGNAL(valueChanged(int)), this, SLOT(OnOptAgcAttak(int)));
     connect(pOpt->ui.sbAgcDecay, SIGNAL(valueChanged(int)), this, SLOT(OnOptAgcDecay(int)));
     connect(pOpt->ui.sbAgcHang, SIGNAL(valueChanged(int)), this, SLOT(OnOptAgcHang(int)));
     connect(pOpt->ui.sbAgcHangThresh, SIGNAL(valueChanged(int)), this, SLOT(OnOptAgcHangThr(int)));
     connect(pOpt->ui.sbVacRxGain, SIGNAL(valueChanged(int)), this, SLOT(OnVacRxGain(int)));
     connect(pOpt->ui.sbVacTxGain, SIGNAL(valueChanged(int)), this, SLOT(OnVacTxGain(int)));
     connect(pOpt, SIGNAL(SoundCardOptChanged()), this, SLOT(OnSoundOptChanged()));
     // Low latency (Options -> Audio): RX0 ring margin (applied at once, the ring is filled to
     // the new value) and the delay of each stage, shown twice a second while the page is open
     connect(pOpt->sbRxMarginMs, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int ms) {
         pSdrCtrl->setRxMarginMs(ms);
     });
     // AGC look-ahead (Options -> DSP -> AGC), both receivers alike
     {
         auto applyLook = [this]() {
             pDsp->setQuiskAgcLookAhead(pOpt->sbAgcLookMs->value());
             pDsp2->setQuiskAgcLookAhead(pOpt->sbAgcLookMs->value());
         };
         connect(pOpt->sbAgcLookMs, QOverload<int>::of(&QSpinBox::valueChanged), this, applyLook);
         applyLook();
     }
     {
         QTimer *latTimer = new QTimer(this);
         connect(latTimer, &QTimer::timeout, this, [this]() {
             if(!pOpt->isVisible())
                 return;
             // Options -> SDR -> Audio: the codec of Micron-TRX
             {
                 QString t = "Codec: off", col = "#a0a0a0";
                 const bool want = pOpt->chbCodecMic->isChecked() || pOpt->chbCodecSpk->isChecked();
                 switch(pSdrCtrl->codecState())
                 {
                 case MicronTrx::CODEC_ST_OFF:
                     t = want ? "Codec: set up at Start" : "Codec: off";
                     break;
                 case MicronTrx::CODEC_ST_CHECK:
                     t = "Codec: checking...";
                     col = "#e0c060";
                     break;
                 case MicronTrx::CODEC_ST_READY:
                 {
                     const float db = pSdrCtrl->codecMicDb();
                     t = QString("Codec OK, mic %1").arg(db > -150.0f ? QString("%1 dBFS").arg(qRound(db)) : QString("0 (all zero)"));
                     col = "#60d060";
                     break;
                 }
                 default:
                     t = "Codec: no answer (CDC = 0)";
                     col = "#ff6060";
                     break;
                 }
                 if(pSdrCtrl->codecPending())
                 {
                     t = "Codec: changes at the next Start";
                     col = "#e0c060";
                 }
                 if(pOpt->lbCodecState->text() != t)
                 {
                     pOpt->lbCodecState->setText(t);
                     pOpt->lbCodecState->setStyleSheet("QLabel { color: " + col + "; }");
                 }
                 // the device counters of the speaker stream (UCP 15 / 16 / 17)
                 {
                     const int c15 = pSdrCtrl->devUcpStat(0), c16 = pSdrCtrl->devUcpStat(1), c17 = pSdrCtrl->devUcpStat(2);
                     const QString d = c15 < 0 ? QString("Device: no UCP")
                         : QString("Device: CDA lost %1, buff error %2, parse %3").arg(c15).arg(c16).arg(c17);
                     if(pOpt->lbCodecDev->text() != d)
                         pOpt->lbCodecDev->setText(d);
                 }
             }
             // Options -> DSP -> AGC: the filter of the active receiver now
             {
                 DspUnit *d = (rxFocus == 1 && rx2Running && dsp2Opened) ? pDsp2 : pDsp;
                 if(d->quiskRxTaps() > 0)
                     pOpt->lbRxDspInfo->setText(QString("Filter: %1 taps\nat %2 kHz, delay %3 ms")
                         .arg(d->quiskRxTaps()).arg(d->quiskRxRate() / 1000.0, 0, 'g', 3)
                         .arg(d->quiskRxDelayMs(), 0, 'f', 1));
                 else
                     pOpt->lbRxDspInfo->setText("");
                 QString wi = DspUnit::wdspInfo();
                 if(DspUnit::wdsp() && !d->wdspReady())
                     wi += " (preparing, first start: some seconds)";
                 pOpt->lbRxDspInfo->setToolTip(wi.isEmpty() ? QString("WDSP: not loaded yet") : wi);
             }
             // Options -> DSP -> AGC: the noise at the output against the AGC level now
             if(pOpt->lbQAgcNow->isVisible() &&
                QDateTime::currentMSecsSinceEpoch() > pOpt->lbQAgcNow->property("holdUntil").toLongLong())
             {
                 DspUnit *d = dspRx();
                 double n = d->quiskAgcInNoiseDb();
                 const int rf = OptBands[CurrentBandIndex].RfGain;
                 const int g = pOpt->sbQAgcMax->value() + rf;
                 QString l1 = QString("RF %1 dB, AGC gain %2 dB").arg(rf).arg(g);
                 if(rfFloorValid)
                     l1 += QString(", floor %1 dB").arg(rfFloorLast, 0, 'f', 1);
                 QString l2;
                 if(n <= -190.0)
                     l2 = "Noise: press Start.";
                 else
                     l2 = QString("Noise now %1 dB against the AGC level").arg(n + g - QRxChain::agcMaxOutDb(), 0, 'f', 1);
                 QString l3 = (dspRx()->SdrMode == FDV) ? QString("Auto RF: off in FreeDV (RF kept)")
                            : pOpt->chbQAgcAutoRf->isChecked()
                            ? (rfKValid ? QString("Auto RF: on, target %1 dB").arg(pOpt->sbQAgcNoise->value())
                                        : QString("Auto RF: learning the noise (listen a few s in SSB)"))
                            : QString("Auto RF: off");
                 pOpt->lbQAgcNow->setText(l1 + "\n" + l2 + "\n" + l3);
             }
             if(!ui->pbStart->isChecked() || !isStarted)
             {
                 pOpt->lbAudioLatency->setText("Delay: press Start");
                 return;
             }
             const double fs = 48000.0;
             const int n = pSdrCtrl->audioBufferFrames();                       // sound card block
             const int b = QRxChain::METER_BLOCK;                                // S-meter block
             const double ringMs = pSdrCtrl->rxRingMs();                         // measured
             // the receiver (QUISK): no DSP block; its filters + AGC look-ahead
             const double dspMs = pDsp->quiskRxDelayMs();
             unsigned dspUnder = pDsp->wdspUnderruns() + (dsp2Opened ? pDsp2->wdspUnderruns() : 0);
             double cardMs = pSdrCtrl->audioOutLatencyMs();
             if(cardMs <= 0.0)
                 cardMs = n * 1000.0 / fs;
             const double total = ringMs + dspMs + cardMs;
             pOpt->lbAudioLatency->setText(QString(
                 "Receive delay (antenna -> speakers):\n"
                 "  RX buffer (Micron-TRX):  %1 ms\n"
                 "  DSP (QUISK):  ~%2 ms\n"
                 "  Sound card:  %3 ms\n"
                 "  Total:  ~%4 ms\n"
                 "%5, %6, %11 Hz\n"
                 "Buffers: audio %7, S-meter %8\n"
                 "Underruns: RX %9, DSP %10")
                 .arg(qRound(ringMs)).arg(qRound(dspMs)).arg(qRound(cardMs)).arg(qRound(total))
                 .arg(pSdrCtrl->audioApi())
                 .arg(pSdrCtrl->audioExclusive() ? "exclusive mode" : "normal mode")
                 .arg(n).arg(b)
                 .arg(pSdrCtrl->rxUnderruns())
                 .arg(dspUnder)
                 .arg(qRound(pSdrCtrl->audioDeviceRate())));
         });
         latTimer->start(500);
     }
     ui->pbCwMacro->hide();             // the CW macros of the program's keyer are gone (the device keys)
     // TX-LINKS 4: connect(pCatManager, SIGNAL(txMode()), this, SLOT(onCatTx()));	// CAT TX/RX commands
     // TX-LINKS 4: connect(pCatManager, SIGNAL(rxMode()), this, SLOT(onCatRx()));
     connect(pOpt->ui.pbLoad, SIGNAL(clicked()), this, SLOT(OnLoad()));
     // the device (Micron-TRX / SDR-Micron) and its configuration
     connect(pOpt->ui.cbSdrType, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) { applyDeviceCaps(); });
     connect(pOpt->ui.pbPluginConfig, &QPushButton::clicked, this, [this]() { loadDeviceConfig(); });
     connect(pOpt->ui.pbSaveAs, SIGNAL(clicked()), this, SLOT(OnSaveAs()));
     connect(ui->pbTone, SIGNAL(clicked()), this, SLOT(OnTune()));
     connect(pMem->pIqList, SIGNAL(isRec(bool)), this, SLOT(setLockIsRec(bool)));
     connect(pMem->pIqList, SIGNAL(isPlay(bool)), this, SLOT(setLockIsPlay(bool)));
     connect(pMem->pIqList, SIGNAL(isPaused(bool)), this, SLOT(setIsPause(bool)));
     connect(pMem->pIqList, SIGNAL(isChangedPlayFile(bool)), this, SLOT(changedPlayFile(bool)));
     connect(ui->pbRitOn, SIGNAL(toggled(bool)), pGraph->pGl, SLOT(setRit(bool)));
     // XIT: the TX frequency (txFreqNow, kept in the device every update) and the TX shade of
     // the panorama shifted by the XIT field; reset sets it to 0
     connect(ui->pbXitOn, &QPushButton::toggled, pGraph->pGl, &Panarama::setXit);
     connect(ui->sbXit, QOverload<int>::of(&QSpinBox::valueChanged), pGraph->pGl, &Panarama::setXitValue);
     connect(ui->pbXitReset, &QPushButton::clicked, this, [this]() { ui->sbXit->setValue(0); });
     connect(ui->sbRit, SIGNAL(valueChanged(int)), pGraph->pGl, SLOT(setRitValue(int)));
     connect(pGraph->pGl, SIGNAL(ChangeRitValue(int)), ui->sbRit, SLOT(setValue(int)));
     connect(ui->pbRitReset, SIGNAL(clicked()), this, SLOT(resetRitValue()));
     connect(pOpt, SIGNAL(wavePathChanged(QString)), this, SLOT(setWavePath(QString)));
     saveDdsFreq = pGraph->pGl->GetDDSFreq();
     pMem->pIqList->setWaveDir(pOpt->getWaveFilesDirLocation());
     connect(ui->pbVoicePlay, SIGNAL(toggled(bool)), this, SLOT(onPlayVoice(bool)));
     connect(pVoiceRec, SIGNAL(statePlay(bool)), this, SLOT(onPlayVoice(bool)));
     connect(ui->pbVoiceRec, SIGNAL(toggled(bool)), this, SLOT(onRecVoice(bool)));
     connect(ui->sbVarLowFreq, SIGNAL(valueChanged(int)), this, SLOT(OnChangeBandFilter(int)));
     connect(ui->sbVarHighFreq, SIGNAL(valueChanged(int)), this, SLOT(OnChangeBandFilter(int)));
     connect(pGraph->pGl, SIGNAL(changedFps(int)), this, SLOT(setUpdateTime(int)));
     connect(ui->pbRitOn, SIGNAL(toggled(bool)), this, SLOT(setRxEnable(bool)));
     connect(ui->sbRit, SIGNAL(valueChanged(int)), pDsp, SLOT(SetRitValue(int)));
     connect(ui->pbVfoB_Up_Band, SIGNAL(clicked()), this, SLOT(changedVfoBUp()));
     connect(ui->pbVfoB_Down_Band, SIGNAL(clicked()), this, SLOT(changedVfoBDown()));
     // TX delay of the device (UCP 58, Options -> TX/RX) and the SPK button (UCP 43, audio output)
     connect(pOpt->ui.sbPaTxDelayValue, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int v) { pSdrCtrl->setTxDelay(v); });
     connect(ui->pbSpk, &QPushButton::toggled, this, [this](bool on) { pSdrCtrl->setSpeaker(on); });
     connect(pOpt->ui.hsVoiceVolumeTx, SIGNAL(valueChanged(int)), pVoiceRec, SLOT(setScaleDb(int)));

     setLock(LOCK_ALL);
     readSettings();
     applyDeviceCaps();                 // the device of the settings: its controls
     OnStart(false);

     saveVolume = ui->slVol->value();

     selectBand(crBand, BAND_LIVE);
     setLock(LOCK_MOX | LOCK_TONE | LOCK_VOICE | LOCK_DDS | LOCK_BAND);
     initVfoB();
     // at the start the receiver is in the middle of the screen (after the layout is done)
     QTimer::singleShot(300, this, [this]() { pGraph->pGl->centerOnReceiver(); });


}

MicronSDR::~MicronSDR()
{
    qDebug() << "MicronSDR: destructor";
    armExitDiagnostics();
    if(pPsWin)
    {
        delete pPsWin;
        pPsWin = 0;
    }
    if(pWb)
    {
        delete pWb;                     // RX1 off (the device is still here)
        pWb = 0;
    }
    if(pPs)
    {
        delete pPs;                     // its thread uses the TX DSP and the device: ended first
        pPs = 0;
    }
    if(pCwSnd)
    {
        delete pCwSnd;                  // its thread ends with the key up (pSdrCtrl still here)
        pCwSnd = 0;
    }
    if(pCwDec)
        pCwDec->setActive(false);       // the audio thread stops feeding it (deleted at the end)
    if(pRttyDec)
        pRttyDec->setActive(false);
    if(pFtPanel)
    {
        delete pFtPanel;                // the FTX window: no parent (before pFt, its unit)
        pFtPanel = 0;
    }
    if(pJs8Panel)
    {
        delete pJs8Panel;               // the JS8 window: the same
        pJs8Panel = 0;
    }
    // Every Qt object deleted here is guarded: an object whose parent was deleted before it is
    // gone already, a second delete would corrupt the heap (a crash without a report). Each step
    // is logged, so the log shows where an exit stops.
    struct Del { const char *name; QPointer<QObject> guard; QObject *obj; };
    QObject *objs[] = { pVfoB, pAudThr, pCalibrateSC, pTimer, pAbout, pDsp, pDsp2, pDspTx,
                        pCatManager, pSM, pMem, pGraph, pSmeter, pPanel, Splitter, pBandBut,
                        pFiltBut, pEqBut, pMenuPreamp, pAgPreamp, pMenuAgc, pAgAgc, pMenuStep,
                        pAgStep, pDg0, pDg1, pDg2, pDg3, pDg4, pDg5, pDg6, pDg7, pDg8, pDg9,
                        pMenuFreqUpDown, pFupDownAct, pMnFudTimer, pSdrCtrl, pTxSplitPb };
    static const char *names[] = { "VfoB", "AudioThread", "CalibrateSC", "Timer", "About", "Dsp",
                        "Dsp2", "DspTx", "CatManager", "SM", "Mem", "Graph", "Smeter", "Panel",
                        "Splitter", "BandBut", "FiltBut", "EqBut", "MenuPreamp", "AgPreamp",
                        "MenuAgc", "AgAgc", "MenuStep", "AgStep", "Dg0", "Dg1", "Dg2", "Dg3", "Dg4",
                        "Dg5", "Dg6", "Dg7", "Dg8", "Dg9", "MenuFreqUpDown", "FupDownAct",
                        "MnFudTimer", "SdrCtrl", "TxSplitPb" };
    const int n = sizeof(objs) / sizeof(objs[0]);
    Q_STATIC_ASSERT(sizeof(objs) / sizeof(objs[0]) == sizeof(names) / sizeof(names[0]));
    QVector<Del> dels;
    for(int i = 0; i < n; i++)
        dels.append(Del{ names[i], QPointer<QObject>(objs[i]), objs[i] });
    if(pTimer && pTimer->isActive())
        pTimer->stop();
    if(pMnFudTimer && pMnFudTimer->isActive())
        pMnFudTimer->stop();
    delete ui;
    ui = 0;
    for(int i = 0; i < dels.size(); i++)
    {
        if(!dels[i].obj)
            continue;
        if(!dels[i].guard)
        {
            qDebug() << "MicronSDR: exit:" << dels[i].name << "already deleted (by its parent)";
            continue;
        }
        qDebug() << "MicronSDR: exit: delete" << dels[i].name;
        delete dels[i].guard.data();
    }
    pDsp2 = 0;
    pDspTx = 0;
    qDebug() << "MicronSDR: exit: delete VoiceRec";
    delete pVoiceRec;
    qDebug() << "MicronSDR: exit: delete PaVac";
    delete pPaVac;
    qDebug() << "MicronSDR: exit: delete Vac";
    delete pVac;
    if(pCwDec)
    {
        qDebug() << "MicronSDR: exit: delete CwDecoder";
        delete pCwDec;                  // the audio is stopped by now (SdrCtrl deleted)
        pCwDec = 0;
    }
    if(pRttyDec)
    {
        qDebug() << "MicronSDR: exit: delete RttyDecoder";
        delete pRttyDec;
        pRttyDec = 0;
    }
    qDebug() << "MicronSDR: destructor done";
}

// Sound card settings changed (Options): only the audio is restarted - the sound card stream, the
// audio buffer size of the DSPs and VAC. The device (Micron) keeps running, nothing is re-tuned.
void MicronSDR::OnSoundOptChanged()
{
    if(!ui->pbStart->isChecked() || !isStarted)
        return;
    pSdrCtrl->stopAudio();
    pPaVac->stop();
    pVac->close();
    const int frames = pOpt->ui.cbPaBufferSize->currentText().toInt();
    pDsp->SetAudioSize(frames);
    pDsp->AudioReset();                 // after the sizes (see configureDspTx)
    if(dsp2Opened)
    {
        pDsp2->SetAudioSize(frames);
        pDsp2->AudioReset();
    }
    if(dspTxOpened)
    {
        pDspTx->SetAudioSize(frames);
        pDspTx->AudioReset();
    }
    pAudThr->setFrameSize(256<<pOpt->ui.cbPaBufferSize->currentIndex());
    if(pOpt->ui.chbVacEnable->isChecked())
    {
        pVac->open(pOpt->ui.cbPaVacSampleRate->currentText().toInt(),  pOpt->ui.cbPaSampleRate->currentText().toInt());
        pVac->setInGain((float)pOpt->ui.sbVacRxGain->value());
        pVac->setOutGain((float)pOpt->ui.sbVacTxGain->value());
        VacOpt.cbPaDriverIndex = pOpt->ui.cbPaVacDriver->currentIndex();
        VacOpt.cbPaOutIndex = pOpt->ui.cbPaVacOut->currentIndex();
        VacOpt.cbPaInIndex = pOpt->ui.cbPaVacIn->currentIndex();
        VacOpt.cbPaChannelsIndex = 0;
        VacOpt.cbPaSampleRate = pOpt->ui.cbPaVacSampleRate->currentText().toInt();
        VacOpt.cbPaBufferSizeIndex = pOpt->ui.cbPaVacBufferSize->currentIndex()+1;
        VacOpt.sbPaLattency = pOpt->ui.sbPaVacLattency->value();
        VacOpt.sbDdsMul = 0;
        pPaVac->setParam(&VacOpt);
        pPaVac->start(VacCallBack);
        pVac->reset();
    }
    pSdrCtrl->startAudio();
}

void MicronSDR::OnShowSM(bool IsShow)
{
    if(IsShow)
        pSM->show();
    else
        pSM->hide();
}

void MicronSDR::closeEvent(QCloseEvent *event)
{
    // closing while started: first the normal Stop (TX off, audio, device, timers), then the rest
    qDebug() << "MicronSDR: closeEvent, started" << ui->pbStart->isChecked() << "band" << CurrentBandIndex
             << "mode" << OptBands[CurrentBandIndex].CurrentModeIndex << "button" << pModeBut->checkedId();
    if(pOpt->fwLoader->isBusy())
    {
        QMessageBox::warning(this, "Micron TRX", "FirmWare writing is in progress, please wait.\n"
                             "Closing now would leave the FirmWare incomplete.");
        event->ignore();
        return;
    }
    pOpt->fwLoader->shutdown();         // the bootloader: new FirmWare started (RFW), device closed
    if(ftOn)
        ftExit();                       // the window back to its size, the receiver as before FT
    rtdRestore();                       // RTD: the mode and the filter as before it (saved so)
    if(wbOpen())
        pWb->close();                   // the WB window: RX1 off, RX2 back as it was
    if(ui->pbStart->isChecked())
        OnStart(false);
    if(UpdatesTimerID)
    {
        killTimer(UpdatesTimerID);
        UpdatesTimerID = 0;
    }

    if(skipSaveOnExit)
        qDebug() << "MicronSDR: closeEvent(): settings not saved (a config is loaded at the restart)";
    else
    {
        if(!writeSettings())
        {
            event->ignore();
            return;
        }
    }

    if(panWindow)
        panPopOut(false, false);        // v357: docked for the end (its geometry saved), popped out at the next start
    if(pOpt->isVisible())
        pOpt->hide();
    if(pAbout->isVisible())
        pAbout->hide();
    if(pSdrCtrl->IsStart())
        pSdrCtrl->Stop();
    if(pSM->isVisible())
        pSM->close();

    pOpt->StopProgs();
    // the DSPs (the audio is stopped): the transmitter closes its WDSP channel
    pDsp->Close();
    if(dsp2Opened)
        pDsp2->Close();
    if(dspTxOpened)
    {
        pDspTx->Close();
        dspTxOpened = false;
    }
    // the GL objects of the panorama while its window still exists (a crash at exit before)
    if(pGraph && pGraph->pGl)
        pGraph->pGl->releaseGL();
    qDebug() << "MicronSDR: closeEvent done";
    pSdrCtrl->Close();
    pPaVac->close();
#ifdef Q_OS_WIN
    pPanel->onClose();
#endif
}

void MicronSDR::resizeEvent(QResizeEvent *event)
{
    if(statusBar)
        statusBar->setWindowSize(width(), height());
    Splitter->resize(ui->WdgMainGraph->size());
    ui->wdgSmeter->resize(ui->widget_16->size());
    pSmeter->resize(ui->wdgSmeter->size());
}

#ifdef Q_OS_WIN
void cloakUntilPainted(QWidget *w, Panarama *pan);     // v329, below
#endif

void MicronSDR::showEvent(QShowEvent *event)
{
#ifdef Q_OS_WIN
    static bool firstShow = true;       // v329: no visible redraw at the start
    if(firstShow)
    {
        firstShow = false;
        cloakUntilPainted(this, pGraph->pGl);
    }
#endif
    static bool firstFloat = true;      // v357: the panorama popped out as at the end of the last run
    if(firstFloat)
    {
        firstFloat = false;
        QSettings st(QDir::homePath() + "/MicronSDR/Options.ini", QSettings::IniFormat);
        if(st.value("PanWindow/Floating", false).toBool())
            QTimer::singleShot(0, this, [this]() { panPopOut(true, false); });
    }
    applyWindowsCaption();
    Splitter->resize(ui->WdgMainGraph->size());
    ui->wdgSmeter->resize(ui->widget_16->size());
    pSmeter->resize(ui->wdgSmeter->size());
}

void MicronSDR::onPaVacDriverChanged(int Index)
{
    pOpt->ui.cbPaVacIn->clear();
    pOpt->ui.cbPaVacIn->addItems(pPaVac->inDevName(Index));
    pOpt->ui.cbPaVacOut->clear();
    pOpt->ui.cbPaVacOut->addItems(pPaVac->outDevName(Index));
}

// CW speed, break-in and its delay (main window): the keyer is in the device now (UCP 50, 59 -
// the device keyer settings come next)
void MicronSDR::onCwSpeed(int speed)
{
    pOpt->ui.sbKeyerSpeed->setValue(speed);     // -> sendKeyer
}

// The keyer settings of Options -> Keyer to the device (UCP 50..57, 59; protocol names)
void MicronSDR::sendKeyer()
{
    MicronTrx::KeyerSettings k;
    k.speed = pOpt->ui.sbKeyerSpeed->value();
    k.paddleSwap = pOpt->ui.chbPaddleSwap->isChecked();
    k.mode = pOpt->ui.cbKeyerMode->currentIndex();
    k.weight = pOpt->ui.sbKeyerWeight->value();
    if(pCwSnd)
    {
        pCwSnd->setWeight(k.weight);    // the CW messages: the same speed and weight
        pCwSnd->setSpeed(k.speed);
    }
    k.autoSpace = pOpt->ui.chbAutoSpace->isChecked();
    k.sideToneLevel = qRound(255.0 * pOpt->ui.slSideToneLevel->value() / 99.0);     // 0..99 % -> 0..255
    k.sideToneFreq10 = qRound(pOpt->ui.sbSideToneFreq->value()/10.0);
    k.cwDemo = pOpt->ui.chbCwDemo->isChecked();
    k.hangTime10 = qRound(pOpt->ui.sbHangTime->value()/10.0);
    pSdrCtrl->setKeyer(k);
}

void MicronSDR::adcMeters(int Ufwd, int Uref)
{
    double Ufwdf, Ureff, Swr;
    double Pwr;
    Ufwdf = Ufwd*5.0/256.0;
    Ureff = Uref*5.0/256.0;

    if((Ufwdf - Ureff) < 0.01)
        Swr = 11.0;
    else
    {
        Swr = (Ufwdf + Ureff)/(Ufwdf - Ureff);
        Swr = qMin(Swr, 11.0);
    }

    float a5 = -2.733324;
    float a4 = 17.754560;
    float a3 = -42.511845;
    float a2 = 50.504433;
    float a1 = -20.072973;
    float a0 = 3.368461;
    Pwr = a5*qPow(Ufwdf, 5) + a4*qPow(Ufwdf, 4) +a3*qPow(Ufwdf, 3) + a2*Ufwdf*Ufwdf + a1*Ufwdf + a0;
    if(Ufwdf < 0.35)
        Pwr = 0;
    if(Pwr < 0.6)
        Swr = 1.0;
    pSmeter->SetPowerMeterVal(qMax(Pwr, 0.0));
    pSmeter->SetSwrMeterVal(Swr);
}

void MicronSDR::onXvtrxEnable(bool enable)
{
    ui->pb2M->setEnabled(enable);
    ui->pb07M->setEnabled(enable);
    pOpt->ui.gbXvtrxOpt->setVisible(enable);
}

void MicronSDR::onCalibrationGen(bool status)
{
    pSdrCtrl->setCalGen(status);
}

void MicronSDR::SetVhfOsc(double MHz)
{
    pSdrCtrl->setVhfOsc(MHz*1000000);
    pSdrCtrl->SetDdsFreq(OptBands[CurrentBandIndex].MainFreq - FilterPosFreq);
}

void MicronSDR::SetUhfOsc(double MHz)
{
    pSdrCtrl->setUhfOsc(MHz*1000000);
    pSdrCtrl->SetDdsFreq(OptBands[CurrentBandIndex].MainFreq - FilterPosFreq);
}

void MicronSDR::pushState()
{
    saveVfoA   = FreqNum;
    saveFilter = pGraph->pGl->GetFilter();
    saveFiltId = pFiltBut->checkedId();
    saveMode   = pModeBut->checkedId();
    savePreamp = pAgPreamp->actions().indexOf(pAgPreamp->checkedAction());
    saveWinType = pOpt->GetWindowType();
}

void MicronSDR::popState()
{
    OnIF(saveFilter);
    OnChangeStationFreq(saveVfoA);
    OnChangeMode(saveMode);
    pFiltBut->button(saveFiltId)->setChecked(true);
    OnChangeFilter(saveFiltId);
    pOpt->SetWindowType(saveWinType);
    OnChangePreamp(savePreamp);
}

void MicronSDR::OnUpdateDataTime()
{
    if(statusBar)
        statusBar->tick();
    QDateTime dtime = QDateTime::currentDateTime();
    if(IsUtcTime)
    {
        QDateTime UtcTime = dtime.toUTC();
        ui->pbTime->setText(tr(" Time: ") + UtcTime.time().toString(Qt::TextDate)+ " UTC");
        ui->lbDate->setText(tr(" Date: ") + UtcTime.date().toString() + "     ");
    }
    else
    {
        QDateTime UtcTime = dtime;
        ui->pbTime->setText(tr(" Time: ") + UtcTime.time().toString(Qt::TextDate)+ " LOC");
        ui->lbDate->setText(tr(" Date: ") + UtcTime.date().toString() + "     ");
    }
}

bool MicronSDR::writeSettings()
{
    if(rxFocus == 1)
        setRxFocus(0);          // the live state on the screen must be RX1's

    qDebug() << "MicronSDR: writeSettings() band" << CurrentBandIndex << "mode" << OptBands[CurrentBandIndex].CurrentModeIndex
             << "button" << pModeBut->checkedId() << "filter" << OptBands[CurrentBandIndex].Mode[OptBands[CurrentBandIndex].CurrentModeIndex].FilterIndex;
    vfoBVal[numBandVfoB] = pVfoB->value();
    vfoBVal[numBandVfoB] = ui->pbVfoB->isChecked();
    bool state = false;
retry:
    QFileInfo fInfo(QDir::homePath()+"/MicronSDR/Options.ini");
    if(fInfo.isFile())
    {
        if(!fInfo.isWritable())
        {
            state = QFile::remove(QDir::homePath()+"/MicronSDR/Options.ini");
            if(!state)
            {
                QDesktopServices::openUrl(QUrl::fromLocalFile(QDir::homePath() + "/MicronSDR"));
                 QMessageBox msgBox;
                 msgBox.setText("Write settings error!");
                 msgBox.setInformativeText("Options.ini file is write protected.\nPlease delete the Options.ini file!");
                 msgBox.setStandardButtons(QMessageBox::Retry | QMessageBox::Cancel | QMessageBox::Close);
                 msgBox.setDefaultButton(QMessageBox::Retry);
                 int ret = msgBox.exec();
                 switch (ret)
                 {
                   case QMessageBox::Retry:
                       goto retry;
                       break;
                   case QMessageBox::Cancel:
                       return false;
                       break;
                   case QMessageBox::Close:
                   default:
                       break;
                 }
            }
        }
    }
    fInfo.setFile(QDir::homePath()+"/MicronSDR/SunSDR.ini");
        if(fInfo.isFile())
        {
            if(!fInfo.isWritable())
            {
                state = QFile::remove(QDir::homePath()+"/MicronSDR/SunSDR.ini");
                if(!state)
                {
                    QDesktopServices::openUrl(QUrl::fromLocalFile(QDir::homePath() + "/MicronSDR"));

                     QMessageBox msgBox;
                     msgBox.setText("Write settings error!");
                     msgBox.setInformativeText("SunSDR.ini file is write protected.\nPlease delete the SunSDR.ini file!");
                     msgBox.setStandardButtons(QMessageBox::Retry | QMessageBox::Cancel | QMessageBox::Close);
                     msgBox.setDefaultButton(QMessageBox::Retry);
                     int ret = msgBox.exec();
                     switch (ret)
                     {
                       case QMessageBox::Retry:
                           goto retry;
                           break;
                       case QMessageBox::Cancel:
                           return false;
                           break;
                       case QMessageBox::Close:
                       default:
                           break;
                     }
                }
            }
        }


        QSettings settings(QDir::homePath()+"/MicronSDR/Options.ini",  QSettings::IniFormat);
        QSettings setSunSDR(QDir::homePath()+"/MicronSDR/SunSDR.ini",  QSettings::IniFormat);
        int Index = 0;
        QString Str;
        float Val;
        double SettingVal;
        setSunSDR.beginGroup("SunSDR");
            setSunSDR.beginGroup("FileVersion_1_0_0");
                SettingVal = CalibrateLevel[0];
                setSunSDR.setValue("CalibrationPreamp0", SettingVal);
                SettingVal = CalibrateLevel[1];
                setSunSDR.setValue("CalibrationPreamp1", SettingVal);
                SettingVal = CalibrateLevel[2];
                setSunSDR.setValue("CalibrationPreamp2", SettingVal);
                SettingVal = CalibrateLevel[3];
                setSunSDR.setValue("CalibrationPreamp3", SettingVal);
                SettingVal = CalibrateLevel[4];
                setSunSDR.setValue("CalibrationPreamp4", SettingVal);
                setSunSDR.setValue("CalibrationFreq", CalibrateFreq);
                setSunSDR.setValue("CalibTestFreq", pOpt->ui.sbTestFreq->value());
                // Power correction: % of the Drive slider per band (Micron-TRX, 160 .. 10 m)
                for(int b = BAND160M; b <= HAM_LAST_BAND; b++)
                    setSunSDR.setValue(QString("PowerPct%1").arg(b), powerPct[b]);
                for(int b = 0; b <= BAND_COUNT; b++)
                {
                    setSunSDR.setValue(QString("Drive%1").arg(b), driveBand[b]);
                    setSunSDR.setValue(QString("Tone%1").arg(b), toneBand[b]);
                }
                setSunSDR.setValue("DriveTone", driveTone);
                setSunSDR.setValue("SmeterCal", pOpt->ui.sbSmeterCal->value());
                setSunSDR.setValue("SmeterCalBlock1024", true);     // the calibration is for the 1024 block
                setSunSDR.setValue("SmeterAvg", pOpt->ui.chbSmeterAvg->isChecked());
                setSunSDR.setValue("AttLnaComp", pOpt->ui.chbAttComp->isChecked());
                setSunSDR.setValue("LnaLevel", pOpt->ui.sbLnaLevel->value());
                setSunSDR.setValue("DdsOscIndex", pOpt->ui.cbDdsOsc->currentIndex());
                setSunSDR.setValue("XvtrxEnable", pOpt->ui.chbXvtrxEnable->isChecked());
                setSunSDR.setValue("cbXvtrxAntTx", pOpt->ui.cbXvtrxAntTx->currentIndex());
                setSunSDR.setValue("cbXvtrxAntRx", pOpt->ui.cbXvtrxAntRx->currentIndex());
                setSunSDR.setValue("sbVhfOsc", pOpt->ui.sbVhfOsc->value());
                setSunSDR.setValue("sbUhfOsc", pOpt->ui.sbUhfOsc->value());
                setSunSDR.setValue("sb2mSm", pOpt->ui.sb2mSm->value());
                setSunSDR.setValue("sb07mSm", pOpt->ui.sb07mSm->value());
            setSunSDR.endGroup();
        setSunSDR.endGroup();

        settings.beginGroup("MainWindow");
            settings.setValue("SMPosition", pSM->pos());
            settings.setValue("Smeter_options", pSM->getSettings());
            settings.setValue("SM_Enable", ui->pbSm->isChecked());
            settings.setValue("PA", paOn);
            if(this->isFullScreen())
            {
                settings.setValue("Geometry", geometry());
                settings.setValue("Position", MainWindowPos);
            }
            else
            {
                settings.setValue("Size", size());
                settings.setValue("Position", pos());
            }
            settings.setValue("MainStep", pMenuStep->actions().indexOf(pAgStep->checkedAction()));
            settings.setValue("FullScreen", this->isFullScreen());
            settings.setValue("Maximized", this->isMaximized());
            settings.setValue("pbSplit", ui->pbSplit->isChecked());
            settings.setValue("pbLock", ui->pbLock->isChecked());
            settings.setValue("slMonVolume", qRound(MonVolume * 100.0));     // the sound card monitor
            settings.setValue("slDrive", ui->slDrive->value());
            settings.setValue("Preamp", preampActs.indexOf(pAgPreamp->checkedAction()));   // live ATT
            settings.setValue("Lna", lnaOn);                                                // live LNA
            settings.setValue("slMic", ui->slMic->value());
            settings.setValue("UtcTime", IsUtcTime);
            settings.setValue("L_Pannel", ui->pbLpan->isChecked());
            settings.setValue("EqTxOn", EqTxOn);
            settings.setValue("EqRxOn", EqRxOn);
            settings.setValue("TxEq400Hz", ui->slTxEq400->value());
            settings.setValue("TxEq1k5Hz", ui->slTxEq1k5->value());
            settings.setValue("TxEq6kHz", ui->slTxEq6k->value());
            settings.setValue("RxEq400Hz", ui->slRxEq400->value());
            settings.setValue("RxEq1k5Hz", ui->slRxEq1k5->value());
            settings.setValue("RxEq6kHz", ui->slRxEq6k->value());
            settings.setValue("Rx1Vol", ui->slRx1Vol->value());
            settings.setValue("Rx2Vol", ui->slRx2Vol->value());
            settings.setValue("Rx1Bal", ui->slRx1Bal->value());
            settings.setValue("Rx2Bal", ui->slRx2Bal->value());
            settings.setValue("SqlOn", ui->pbSql->isChecked());
            settings.setValue("slSql", ui->slSql->value());
            settings.setValue("GateOn", ui->pbGate->isChecked());
            settings.setValue("slGate", ui->slGate->value());
            settings.setValue("CompOn", ui->pbComp->isChecked());
            settings.setValue("slComp", ui->slComp->value());
            settings.setValue("CpdrOn", ui->pbCpdr->isChecked());
            settings.setValue("slCpdr", ui->slCpdr->value());
            settings.setValue("CwPitch", ui->slPitch->value());
            settings.setValue("BreakIn", ui->chbBreakIn->isChecked());
            settings.setValue("CwMonitor", ui->pbMon->isChecked());
            settings.setValue("Duplex", ui->pbDup->isChecked());
            settings.setValue("CwDelay", ui->sbCwDelay->value());
            settings.setValue("slSpectrumRate", ui->slSr->value());
            settings.setValue("slWfallRate", ui->slWr->value());
            settings.setValue("Frequency", FreqNum);
            settings.setValue("VfoB", pVfoB->value());
            settings.setValue("OnRit", ui->pbRitOn->isChecked());
            settings.setValue("RitValue", ui->sbRit->value());
            settings.setValue("OnXit", ui->pbXitOn->isChecked());
            settings.setValue("XitValue", ui->sbXit->value());
            Index = pMenuStep->actions().indexOf(pAgStep->checkedAction());
            pGraph->pGl->SetStepDDS(Index);
            settings.setValue("Step", Index);
            QStringList StrList;
            QString n;
            for(int i = 0; i < pMenuFreqUpDown->actions().count(); i++)
                StrList.append(pMenuFreqUpDown->actions().at(i)->iconText());
            settings.setValue("MenuFrequencyMemory", StrList);
            StrList.clear();
            for(int i = 0; i < pMenuFreqUpDown->actions().count(); i++)
            {
                n.setNum(pMenuFreqUpDown->actions().at(i)->data().toInt());
                StrList.append(n);
            }
            settings.setValue("MenuFilterFrequencyMemory", StrList);
            settings.setValue("MenuFrequencyMemory_checked_index", pMenuFreqUpDown->actions().indexOf(pFupDownAct->checkedAction()));
            settings.setValue("Filter", pGraph->pGl->GetFilter());
            if(ui->pbMemPan->isChecked() && Splitter->count() >= 2) splitOpt = Splitter->saveState();
            settings.setValue("GraphSplitterPos", splitOpt);
            settings.setValue("MemPanel", ui->pbMemPan->isChecked());
            if(pbCWM)
                settings.setValue("CwPanel", pbCWM->isChecked());
            if(pbCWD)
                settings.setValue("CwdPanel", pbCWD->isChecked());
            if(pbRTD)
                settings.setValue("RtdPanel", pbRTD->isChecked());

            settings.beginGroup("BandOptions");
                settings.setValue("CurrentBand", CurrentBandIndex);
                for(int iBand = 0; iBand < NUM_BANDS; iBand++)
                {
                    Str.setNum(iBand);
                    settings.beginGroup("Band" + Str);
                        settings.setValue("CurrentMode", OptBands[iBand].CurrentModeIndex);
                        settings.setValue("BandFreq", OptBands[iBand].MainFreq);
                        settings.setValue("Pitch", OptBands[iBand].Pitch);
                        // (FT on: the volume before FT - FT sets it to 0)
                        settings.setValue("slVolume", (ftOn && ftVolSaved.contains(iBand)) ? ftVolSaved.value(iBand) : OptBands[iBand].Volume);
                        settings.setValue("RfAtt", OptBands[iBand].RfGain);
                        for(int iMode = 0; iMode < NUM_MODES; iMode++)
                        {
                            Str.setNum(iMode);
                            settings.beginGroup("Mode" + Str);
                                settings.setValue("PreampIndex", OptBands[iBand].Mode[iMode].cbPreampIndex);
                                settings.setValue("AgcIndex", OptBands[iBand].Mode[iMode].cbAgcIndex);
                                settings.setValue("BinEnable", OptBands[iBand].Mode[iMode].BinEnable);
                                settings.setValue("NrEnable", OptBands[iBand].Mode[iMode].NrEnable);
                                settings.setValue("AnfEnable", OptBands[iBand].Mode[iMode].AnfEnable);
                                settings.setValue("Nb1Enable", OptBands[iBand].Mode[iMode].Nb1Enable);
                                settings.setValue("Nb2Enable", OptBands[iBand].Mode[iMode].Nb2Enable);
                                settings.setValue("SqlEnable", OptBands[iBand].Mode[iMode].SqlEnable);
                                settings.setValue("SqlValue", OptBands[iBand].Mode[iMode].SqlValue);
                                settings.setValue("GateEnable", OptBands[iBand].Mode[iMode].GateEnable);
                                settings.setValue("GateValue", OptBands[iBand].Mode[iMode].GateValue);
                                settings.setValue("CompEnable", OptBands[iBand].Mode[iMode].CompEnable);
                                settings.setValue("CompValue", OptBands[iBand].Mode[iMode].CompValue);
                                settings.setValue("CpdrEnable", OptBands[iBand].Mode[iMode].CpdrEnable);
                                settings.setValue("CpdrValue", OptBands[iBand].Mode[iMode].CpdrValue);
                                settings.setValue("FilterIndex", OptBands[iBand].Mode[iMode].FilterIndex);
                                settings.setValue("VarFilterH", OptBands[iBand].Mode[iMode].VarFilterH);
                                settings.setValue("VarFilterL", OptBands[iBand].Mode[iMode].VarFilterL);
                            settings.endGroup();
                        }
                    settings.endGroup();
                }
            settings.endGroup();
            // HF / SWL and the tuning memories (one string each: freq, mode, Step x6,
            // filter index x12, filter low x12, filter high x12)
            settings.setValue("SwlMode", swlOn);
            for(int b = 0; b < BAND_COUNT; b++)
                settings.setValue(QString("TuneMemBand%1").arg(b), memToString(btnMem[b]));
            for(int b = 0; b < BAND_COUNT; b++)
                settings.setValue(QString("Rx2MemBand%1").arg(b), rx2Mem[b]);
            settings.setValue("Rx2LastBand", rx2LastBand);
            for(int i = 0; i < SWL_BANDS; i++)
                settings.setValue(QString("TuneMemSwl%1").arg(i), memToString(swlMem[i]));
            {
                // v340: the quick memories
                QStringList l;
                for(const TuneMem &m : quickMem)
                    l << memToString(m);
                settings.setValue("QuickMemories", l);
            }
            {
                // the mode memories (CW, FDV, RTD, the others) of each zone
                QStringList l;
                for(auto it = slotMem.constBegin(); it != slotMem.constEnd(); ++it)
                    l << QString("%1:%2:%3:%4:%5").arg(it.key()).arg(it->freq).arg(it->filt)
                         .arg(it->zoom, 0, 'g', 12).arg(it->zpos, 0, 'g', 12);
                settings.setValue("ModeMemories", l.join(';'));
            }
            for(int g = 0; g < FREQ_GROUPS; g++)
                settings.remove(QString("TuneMemGroup%1").arg(g));     // frequency group memories: gone
            {
                QStringList l;
                for(int k = 0; k < MODE_GROUPS; k++)
                    l << QString::number(liveStep[k]);
                settings.setValue("TuneLiveStep", l.join(","));
            }
            settings.setValue("vfoBval0", vfoBVal[0]);
            settings.setValue("vfoBval1", vfoBVal[1]);
            settings.setValue("vfoBval2", vfoBVal[2]);
            settings.setValue("numBandVfoB", numBandVfoB);
        settings.endGroup();
        settings.beginGroup("SmeterInMainWindow");
            settings.setValue("RxType", pSmeter->GetRxType());
            settings.setValue("TxType", pSmeter->GetTxType());
        settings.endGroup();
        settings.beginGroup("OptionsWindow");
            settings.setValue("Position", pOpt->pos());
            settings.setValue("SDRPluginIndex", pOpt->ui.cbSdrType->currentIndex());
            settings.setValue("Audio_Driver", pOpt->ui.cbPaDriver->currentIndex());
            settings.setValue("Audio_Input", pOpt->ui.cbPaIn->currentIndex());
            settings.setValue("Audio_Output", pOpt->ui.cbPaOut->currentIndex());
            settings.setValue("Audio_InputName", pOpt->ui.cbPaIn->currentText());     // by name: the lists may change
            settings.setValue("Audio_OutputName", pOpt->ui.cbPaOut->currentText());
            settings.setValue("Audio_Channels", pOpt->ui.cbPaChannels->currentIndex());
            settings.setValue("Audio_BufferSize", pOpt->ui.cbPaBufferSize->currentIndex());
            settings.setValue("Audio_SampleRate", pOpt->ui.cbPaSampleRate->currentIndex());
            settings.setValue("Audio_Lattency", pOpt->ui.sbPaLattency->value());
            settings.setValue("Audio_WasapiExclusive", pOpt->chbWasapiExclusive->isChecked());
            settings.setValue("Audio_RxMarginMs", pOpt->sbRxMarginMs->value());
            settings.setValue("Audio_CodecMic", remoteCodecSaved ? remoteCodecMic : pOpt->chbCodecMic->isChecked());
            settings.setValue("Audio_CodecSpk", remoteCodecSaved ? remoteCodecSpk : pOpt->chbCodecSpk->isChecked());
            settings.setValue("Audio_CodecBoost", pOpt->chbCodecBoost->isChecked());
            settings.setValue("Audio_CodecVolume", (ftOn && ftCodecSaved >= 0) ? ftCodecSaved
                              : (volCodec && ui->pbMute->isChecked()) ? saveVolume : codecVolume);
            settings.setValue("Audio_VolCodec", volCodec);
            settings.setValue("Audio_CodecMonVolume", codecMonVolume);
            settings.setValue("Audio_CodecTrim", pOpt->sbCodecTrim->value());
            settings.setValue("Rx_AgcLookAheadMs", pOpt->sbAgcLookMs->value());
            settings.setValue("Fdv_Mode", pFdv->mode());
            settings.setValue("Fdv_Callsign", pOpt->leFdvCall->text());
            settings.setValue("Fdv_Text", pFdvPanel->text());
            settings.setValue("Fdv_FreeText", pOpt->chbFdvFreeText->isChecked());
            if(pPs)
            {
                settings.setValue("PS_On", pbPS->isChecked());
                settings.setValue("PS_D", pPs->delay());
                settings.setValue("PS_DOk", pPs->delaySearched());
                settings.setValue("PS_Conj", pPs->conj());
                settings.setValue("PS_AttAuto", psAttAuto);
                settings.setValue("PS_Att", pSdrCtrl->psAttDb());
                settings.setValue("PS_AutoLoad", psAutoLoad);
                settings.setValue("PS_Mode", pPs->mode());
            }
            for(int k = 0; k < MODE_GROUPS; k++)
            {
                const QString p = QString("Rx_AgcGroup%1_").arg(k);
                settings.setValue(p + "MaxGain", agcGrp[k].maxGain);
                settings.setValue(p + "Noise", agcGrp[k].noise);
                settings.setValue(p + "LookMs", agcGrp[k].lookMs);
                settings.setValue(p + "AutoRf", agcGrp[k].autoRf);
                settings.setValue(p + "NormNoise", agcGrp[k].norm);
            }
            settings.setValue("Rx_AutoRfK", rfKValid ? rfK : 999.0);   // learned: noise loudness vs the floor
            settings.setValue("Audio_MicInGain", pOpt->ui.sbMicInGain->value());
            settings.setValue("LevelerOn", pOpt->ui.chbLevEnable->isChecked());
            settings.setValue("MonLimiter", pOpt->ui.chbMonLimiter->isChecked());
            settings.setValue("LevelerMaxGain", pOpt->ui.sbLevMaxGain->value());
            settings.setValue("LevelerAttack", pOpt->ui.sbLevAttak->value());
            settings.setValue("LevelerHang", pOpt->ui.sbLevHang->value());
            settings.setValue("Audio_LineInGain", pOpt->ui.sbLineInGain->value());
            settings.setValue("Vac_Enable", pOpt->ui.chbVacEnable->isChecked());
            settings.setValue("Vac_Driver", pOpt->ui.cbPaVacDriver->currentIndex());
            settings.setValue("Vac_Input", pOpt->ui.cbPaVacIn->currentIndex());
            settings.setValue("Vac_Output", pOpt->ui.cbPaVacOut->currentIndex());
            settings.setValue("Vac_BufferSize", pOpt->ui.cbPaVacBufferSize->currentIndex());
            settings.setValue("Vac_SampleRate", pOpt->ui.cbPaVacSampleRate->currentIndex());
            settings.setValue("Vac_Lattency", pOpt->ui.sbPaVacLattency->value());
            settings.setValue("Vac_TxGain", pOpt->ui.sbVacTxGain->value());
            settings.setValue("Vac_RxGain", pOpt->ui.sbVacRxGain->value());
            settings.setValue("NR_Taps", pOpt->ui.sbNrTaps->value());
            settings.setValue("NR_Delay", pOpt->ui.sbNrDelay->value());
            settings.setValue("NR_Gain", pOpt->ui.sbNrGain->value());
            settings.setValue("NR_Leak", pOpt->ui.sbNrLeak->value());
            settings.setValue("ANF_Taps", pOpt->ui.sbAnfTaps->value());
            settings.setValue("ANF_Delay", pOpt->ui.sbAnfDelay->value());
            settings.setValue("ANF_Gain", pOpt->ui.sbAnfGain->value());
            settings.setValue("ANF_Leak", pOpt->ui.sbAnfLeak->value());
                    settings.setValue("NB1_Thr", pOpt->ui.sbNb1Thr->value());
                    settings.setValue("NB2_Thr", pOpt->ui.sbNb2Thr->value());
                    settings.setValue("Alc_Attak", pOpt->ui.sbAlcAttak->value());
                    settings.setValue("Alc_Decay", pOpt->ui.sbAlcDecay->value());
                    settings.setValue("Alc_Hang", pOpt->ui.sbAlcHang->value());
                    settings.setValue("Agc_slope", pOpt->ui.sbAgcSlope->value());
                    settings.setValue("Agc_Maxgain", pOpt->ui.sbAgcGain->value());
                    settings.setValue("Agc_Attak", pOpt->ui.sbAgcAttak->value());
                    settings.setValue("Agc_Decay", pOpt->ui.sbAgcDecay->value());
                    settings.setValue("Agc_Hang", pOpt->ui.sbAgcHang->value());
                    settings.setValue("Agc_HangThresh", pOpt->ui.sbAgcHangThresh->value());
                    settings.setValue("Agc_FixGain", pOpt->ui.sbAgcFixGain->value());
                    settings.setValue("Window_type", pOpt->ui.cbWinType->currentIndex());
                    settings.setValue("Polyphase_FFT", pOpt->ui.chbPoliphase->checkState());
                    settings.setValue("TxFilterHighFssb", pOpt->ui.sbTxOutFilterFreqSsb->value());
                    settings.setValue("TxFilterLowFssb", pOpt->ui.sbTxInFilterFreqSsb->value());
                    settings.setValue("TxFilterHighFdig", pOpt->ui.sbTxOutFilterFreqDig->value());
                    settings.setValue("TxFilterLowFdig", pOpt->ui.sbTxInFilterFreqDig->value());
                    settings.setValue("TxFilterHighFam", pOpt->ui.sbTxOutFilterFreqAm->value());
                    settings.setValue("TxFilterHighFfmn", pOpt->ui.sbTxOutFilterFreqFmn->value());
                    settings.setValue("sbAmCarrier", pOpt->ui.sbTxCarrier->value());
                    settings.setValue("sbDigL", pOpt->ui.sbDigL->value());
                    settings.setValue("sbDigU", pOpt->ui.sbDigU->value());
                    settings.setValue("sbCWSpeed", ui->sbSWSpeed->value());
                    settings.setValue("sbDelayTxOut", ui->sbCwDelay->value());
                    settings.setValue("KeyerMode", pOpt->ui.cbKeyerMode->currentIndex());     // the device keyer
                    settings.setValue("KeyerSpeed", pOpt->ui.sbKeyerSpeed->value());
                    settings.setValue("KeyerWeight", pOpt->ui.sbKeyerWeight->value());
                    settings.setValue("PaddleSwap", pOpt->ui.chbPaddleSwap->isChecked());
                    settings.setValue("KeyerAutoSpace", pOpt->ui.chbAutoSpace->isChecked());
                    settings.setValue("SideToneLevelPct", pOpt->ui.slSideToneLevel->value());
                    settings.setValue("SideToneFreq", pOpt->ui.sbSideToneFreq->value());
                    settings.setValue("HangTime", pOpt->ui.sbHangTime->value());
                    settings.setValue("CwDemo", pOpt->ui.chbCwDemo->isChecked());
                    settings.setValue("ExtKeyPort", pOpt->ui.cbKeyPortName->currentText());   // OFF or the COM port
                    settings.setValue("SecKeyPttLine", pOpt->ui.cbKeyPttLine->currentIndex());
                    settings.setValue("SecKeyKeyLine", pOpt->ui.cbKeyKeyLine->currentIndex());
                    settings.setValue("cbProg0", pOpt->ui.cbProg0->isChecked());
                    settings.setValue("cbProg1", pOpt->ui.cbProg1->isChecked());
                    settings.setValue("cbProg2", pOpt->ui.cbProg2->isChecked());
                    settings.setValue("cbProg3", pOpt->ui.cbProg3->isChecked());
                    settings.setValue("cbProg4", pOpt->ui.cbProg4->isChecked());
                    settings.setValue("Prog0", pOpt->PathProg0);
                    settings.setValue("Prog1", pOpt->PathProg1);
                    settings.setValue("Prog2", pOpt->PathProg2);
                    settings.setValue("Prog3", pOpt->PathProg3);
                    settings.setValue("Prog4", pOpt->PathProg4);
                    settings.setValue("SpRate", ui->slSr->value());
                    settings.setValue("WfRate", ui->slWr->value());
                    settings.setValue("CatOn", pOpt->ui.chbCatEnable->isChecked());
                    settings.setValue("CatPortName", pOpt->ui.cbCatPortName->currentIndex());
                    settings.setValue("CatBoudrate", pOpt->ui.cbBaudRate->currentIndex());
                    settings.setValue("CatStopBits", pOpt->ui.cbCatStopBits->currentIndex());
                    settings.setValue("CatParity", pOpt->ui.cbCatParity->currentIndex());
                    settings.setValue("CatData", pOpt->ui.cbCatData->currentIndex());
                    settings.setValue("CatPttLine", pOpt->ui.cbCatPttLine->currentIndex());
                    settings.setValue("CatKeyLine", pOpt->ui.cbCatKeyLine->currentIndex());
                    settings.setValue("PttEnable", pOpt->ui.chbPttEnable->isChecked());
                    settings.setValue("PttPortName", pOpt->ui.cbPttPortName->currentIndex());
                    settings.setValue("PortDtr", pOpt->ui.chbPttDtr->isChecked());
                    settings.setValue("PortRts", pOpt->ui.chbPttRts->isChecked());
                    settings.setValue("SwapLineIn", pOpt->ui.chbSwapLineIn->isChecked());
                    settings.setValue("SwapLineOut", pOpt->ui.chbSwapLineOut->isChecked());
                    settings.setValue("chbExControl", pOpt->ui.chbExtCtrl->isChecked());
                    settings.setValue("chb160Rx1", pOpt->ui.chb160Rx1->isChecked());
                    settings.setValue("chb160Rx2", pOpt->ui.chb160Rx2->isChecked());
                    settings.setValue("chb160Rx3", pOpt->ui.chb160Rx3->isChecked());
                    settings.setValue("chb160Rx4", pOpt->ui.chb160Rx4->isChecked());
                    settings.setValue("chb160Rx5", pOpt->ui.chb160Rx5->isChecked());
                    settings.setValue("chb160Rx6", pOpt->ui.chb160Rx6->isChecked());
                    settings.setValue("chb80Rx1", pOpt->ui.chb80Rx1->isChecked());
                    settings.setValue("chb80Rx2", pOpt->ui.chb80Rx2->isChecked());
                    settings.setValue("chb80Rx3", pOpt->ui.chb80Rx3->isChecked());
                    settings.setValue("chb80Rx4", pOpt->ui.chb80Rx4->isChecked());
                    settings.setValue("chb80Rx5", pOpt->ui.chb80Rx5->isChecked());
                    settings.setValue("chb80Rx6", pOpt->ui.chb80Rx6->isChecked());
                    settings.setValue("chb60Rx1", pOpt->ui.chb60Rx1->isChecked());
                    settings.setValue("chb60Rx2", pOpt->ui.chb60Rx2->isChecked());
                    settings.setValue("chb60Rx3", pOpt->ui.chb60Rx3->isChecked());
                    settings.setValue("chb60Rx4", pOpt->ui.chb60Rx4->isChecked());
                    settings.setValue("chb60Rx5", pOpt->ui.chb60Rx5->isChecked());
                    settings.setValue("chb60Rx6", pOpt->ui.chb60Rx6->isChecked());
                    settings.setValue("chb40Rx1", pOpt->ui.chb40Rx1->isChecked());
                    settings.setValue("chb40Rx2", pOpt->ui.chb40Rx2->isChecked());
                    settings.setValue("chb40Rx3", pOpt->ui.chb40Rx3->isChecked());
                    settings.setValue("chb40Rx4", pOpt->ui.chb40Rx4->isChecked());
                    settings.setValue("chb40Rx5", pOpt->ui.chb40Rx5->isChecked());
                    settings.setValue("chb40Rx6", pOpt->ui.chb40Rx6->isChecked());
                    settings.setValue("chb30Rx1", pOpt->ui.chb30Rx1->isChecked());
                    settings.setValue("chb30Rx2", pOpt->ui.chb30Rx2->isChecked());
                    settings.setValue("chb30Rx3", pOpt->ui.chb30Rx3->isChecked());
                    settings.setValue("chb30Rx4", pOpt->ui.chb30Rx4->isChecked());
                    settings.setValue("chb30Rx5", pOpt->ui.chb30Rx5->isChecked());
                    settings.setValue("chb30Rx6", pOpt->ui.chb30Rx6->isChecked());
                    settings.setValue("chb20Rx1", pOpt->ui.chb20Rx1->isChecked());
                    settings.setValue("chb20Rx2", pOpt->ui.chb20Rx2->isChecked());
                    settings.setValue("chb20Rx3", pOpt->ui.chb20Rx3->isChecked());
                    settings.setValue("chb20Rx4", pOpt->ui.chb20Rx4->isChecked());
                    settings.setValue("chb20Rx5", pOpt->ui.chb20Rx5->isChecked());
                    settings.setValue("chb20Rx6", pOpt->ui.chb20Rx6->isChecked());
                    settings.setValue("chb17Rx1", pOpt->ui.chb17Rx1->isChecked());
                    settings.setValue("chb17Rx2", pOpt->ui.chb17Rx2->isChecked());
                    settings.setValue("chb17Rx3", pOpt->ui.chb17Rx3->isChecked());
                    settings.setValue("chb17Rx4", pOpt->ui.chb17Rx4->isChecked());
                    settings.setValue("chb17Rx5", pOpt->ui.chb17Rx5->isChecked());
                    settings.setValue("chb17Rx6", pOpt->ui.chb17Rx6->isChecked());
                    settings.setValue("chb15Rx1", pOpt->ui.chb15Rx1->isChecked());
                    settings.setValue("chb15Rx2", pOpt->ui.chb15Rx2->isChecked());
                    settings.setValue("chb15Rx3", pOpt->ui.chb15Rx3->isChecked());
                    settings.setValue("chb15Rx4", pOpt->ui.chb15Rx4->isChecked());
                    settings.setValue("chb15Rx5", pOpt->ui.chb15Rx5->isChecked());
                    settings.setValue("chb15Rx6", pOpt->ui.chb15Rx6->isChecked());
                    settings.setValue("chb12Rx1", pOpt->ui.chb12Rx1->isChecked());
                    settings.setValue("chb12Rx2", pOpt->ui.chb12Rx2->isChecked());
                    settings.setValue("chb12Rx3", pOpt->ui.chb12Rx3->isChecked());
                    settings.setValue("chb12Rx4", pOpt->ui.chb12Rx4->isChecked());
                    settings.setValue("chb12Rx5", pOpt->ui.chb12Rx5->isChecked());
                    settings.setValue("chb12Rx6", pOpt->ui.chb12Rx6->isChecked());
                    settings.setValue("chb10Rx1", pOpt->ui.chb10Rx1->isChecked());
                    settings.setValue("chb10Rx2", pOpt->ui.chb10Rx2->isChecked());
                    settings.setValue("chb10Rx3", pOpt->ui.chb10Rx3->isChecked());
                    settings.setValue("chb10Rx4", pOpt->ui.chb10Rx4->isChecked());
                    settings.setValue("chb10Rx5", pOpt->ui.chb10Rx5->isChecked());
                    settings.setValue("chb10Rx6", pOpt->ui.chb10Rx6->isChecked());
                    settings.setValue("chb6Rx1", pOpt->ui.chb6Rx1->isChecked());
                    settings.setValue("chb6Rx2", pOpt->ui.chb6Rx2->isChecked());
                    settings.setValue("chb6Rx3", pOpt->ui.chb6Rx3->isChecked());
                    settings.setValue("chb6Rx4", pOpt->ui.chb6Rx4->isChecked());
                    settings.setValue("chb6Rx5", pOpt->ui.chb6Rx5->isChecked());
                    settings.setValue("chb6Rx6", pOpt->ui.chb6Rx6->isChecked());
                    settings.setValue("chb2Rx1", pOpt->ui.chb2Rx1->isChecked());
                    settings.setValue("chb2Rx2", pOpt->ui.chb2Rx2->isChecked());
                    settings.setValue("chb2Rx3", pOpt->ui.chb2Rx3->isChecked());
                    settings.setValue("chb2Rx4", pOpt->ui.chb2Rx4->isChecked());
                    settings.setValue("chb2Rx5", pOpt->ui.chb2Rx5->isChecked());
                    settings.setValue("chb2Rx6", pOpt->ui.chb2Rx6->isChecked());
                    settings.setValue("chb07Rx1", pOpt->ui.chb07Rx1->isChecked());
                    settings.setValue("chb07Rx2", pOpt->ui.chb07Rx2->isChecked());
                    settings.setValue("chb07Rx3", pOpt->ui.chb07Rx3->isChecked());
                    settings.setValue("chb07Rx4", pOpt->ui.chb07Rx4->isChecked());
                    settings.setValue("chb07Rx5", pOpt->ui.chb07Rx5->isChecked());
                    settings.setValue("chb07Rx6", pOpt->ui.chb07Rx6->isChecked());
                    settings.setValue("chb160Tx1", pOpt->ui.chb160Tx1->isChecked());
                    settings.setValue("chb160Tx2", pOpt->ui.chb160Tx2->isChecked());
                    settings.setValue("chb160Tx3", pOpt->ui.chb160Tx3->isChecked());
                    settings.setValue("chb160Tx4", pOpt->ui.chb160Tx4->isChecked());
                    settings.setValue("chb160Tx5", pOpt->ui.chb160Tx5->isChecked());
                    settings.setValue("chb160Tx6", pOpt->ui.chb160Tx6->isChecked());
                    settings.setValue("chb80Tx1", pOpt->ui.chb80Tx1->isChecked());
                    settings.setValue("chb80Tx2", pOpt->ui.chb80Tx2->isChecked());
                    settings.setValue("chb80Tx3", pOpt->ui.chb80Tx3->isChecked());
                    settings.setValue("chb80Tx4", pOpt->ui.chb80Tx4->isChecked());
                    settings.setValue("chb80Tx5", pOpt->ui.chb80Tx5->isChecked());
                    settings.setValue("chb80Tx6", pOpt->ui.chb80Tx6->isChecked());
                    settings.setValue("chb60Tx1", pOpt->ui.chb60Tx1->isChecked());
                    settings.setValue("chb60Tx2", pOpt->ui.chb60Tx2->isChecked());
                    settings.setValue("chb60Tx3", pOpt->ui.chb60Tx3->isChecked());
                    settings.setValue("chb60Tx4", pOpt->ui.chb60Tx4->isChecked());
                    settings.setValue("chb60Tx5", pOpt->ui.chb60Tx5->isChecked());
                    settings.setValue("chb60Tx6", pOpt->ui.chb60Tx6->isChecked());
                    settings.setValue("chb40Tx1", pOpt->ui.chb40Tx1->isChecked());
                    settings.setValue("chb40Tx2", pOpt->ui.chb40Tx2->isChecked());
                    settings.setValue("chb40Tx3", pOpt->ui.chb40Tx3->isChecked());
                    settings.setValue("chb40Tx4", pOpt->ui.chb40Tx4->isChecked());
                    settings.setValue("chb40Tx5", pOpt->ui.chb40Tx5->isChecked());
                    settings.setValue("chb40Tx6", pOpt->ui.chb40Tx6->isChecked());
                    settings.setValue("chb30Tx1", pOpt->ui.chb30Tx1->isChecked());
                    settings.setValue("chb30Tx2", pOpt->ui.chb30Tx2->isChecked());
                    settings.setValue("chb30Tx3", pOpt->ui.chb30Tx3->isChecked());
                    settings.setValue("chb30Tx4", pOpt->ui.chb30Tx4->isChecked());
                    settings.setValue("chb30Tx5", pOpt->ui.chb30Tx5->isChecked());
                    settings.setValue("chb30Tx6", pOpt->ui.chb30Tx6->isChecked());
                    settings.setValue("chb20Tx1", pOpt->ui.chb20Tx1->isChecked());
                    settings.setValue("chb20Tx2", pOpt->ui.chb20Tx2->isChecked());
                    settings.setValue("chb20Tx3", pOpt->ui.chb20Tx3->isChecked());
                    settings.setValue("chb20Tx4", pOpt->ui.chb20Tx4->isChecked());
                    settings.setValue("chb20Tx5", pOpt->ui.chb20Tx5->isChecked());
                    settings.setValue("chb20Tx6", pOpt->ui.chb20Tx6->isChecked());
                    settings.setValue("chb17Tx1", pOpt->ui.chb17Tx1->isChecked());
                    settings.setValue("chb17Tx2", pOpt->ui.chb17Tx2->isChecked());
                    settings.setValue("chb17Tx3", pOpt->ui.chb17Tx3->isChecked());
                    settings.setValue("chb17Tx4", pOpt->ui.chb17Tx4->isChecked());
                    settings.setValue("chb17Tx5", pOpt->ui.chb17Tx5->isChecked());
                    settings.setValue("chb17Tx6", pOpt->ui.chb17Tx6->isChecked());
                    settings.setValue("chb15Tx1", pOpt->ui.chb15Tx1->isChecked());
                    settings.setValue("chb15Tx2", pOpt->ui.chb15Tx2->isChecked());
                    settings.setValue("chb15Tx3", pOpt->ui.chb15Tx3->isChecked());
                    settings.setValue("chb15Tx4", pOpt->ui.chb15Tx4->isChecked());
                    settings.setValue("chb15Tx5", pOpt->ui.chb15Tx5->isChecked());
                    settings.setValue("chb15Tx6", pOpt->ui.chb15Tx6->isChecked());
                    settings.setValue("chb12Tx1", pOpt->ui.chb12Tx1->isChecked());
                    settings.setValue("chb12Tx2", pOpt->ui.chb12Tx2->isChecked());
                    settings.setValue("chb12Tx3", pOpt->ui.chb12Tx3->isChecked());
                    settings.setValue("chb12Tx4", pOpt->ui.chb12Tx4->isChecked());
                    settings.setValue("chb12Tx5", pOpt->ui.chb12Tx5->isChecked());
                    settings.setValue("chb12Tx6", pOpt->ui.chb12Tx6->isChecked());
                    settings.setValue("chb10Tx1", pOpt->ui.chb10Tx1->isChecked());
                    settings.setValue("chb10Tx2", pOpt->ui.chb10Tx2->isChecked());
                    settings.setValue("chb10Tx3", pOpt->ui.chb10Tx3->isChecked());
                    settings.setValue("chb10Tx4", pOpt->ui.chb10Tx4->isChecked());
                    settings.setValue("chb10Tx5", pOpt->ui.chb10Tx5->isChecked());
                    settings.setValue("chb10Tx6", pOpt->ui.chb10Tx6->isChecked());
                    settings.setValue("chb6Tx1", pOpt->ui.chb6Tx1->isChecked());
                    settings.setValue("chb6Tx2", pOpt->ui.chb6Tx2->isChecked());
                    settings.setValue("chb6Tx3", pOpt->ui.chb6Tx3->isChecked());
                    settings.setValue("chb6Tx4", pOpt->ui.chb6Tx4->isChecked());
                    settings.setValue("chb6Tx5", pOpt->ui.chb6Tx5->isChecked());
                    settings.setValue("chb6Tx6", pOpt->ui.chb6Tx6->isChecked());
                    settings.setValue("chb2Tx1", pOpt->ui.chb2Tx1->isChecked());
                    settings.setValue("chb2Tx2", pOpt->ui.chb2Tx2->isChecked());
                    settings.setValue("chb2Tx3", pOpt->ui.chb2Tx3->isChecked());
                    settings.setValue("chb2Tx4", pOpt->ui.chb2Tx4->isChecked());
                    settings.setValue("chb2Tx5", pOpt->ui.chb2Tx5->isChecked());
                    settings.setValue("chb2Tx6", pOpt->ui.chb2Tx6->isChecked());
                    settings.setValue("chb07Tx1", pOpt->ui.chb07Tx1->isChecked());
                    settings.setValue("chb07Tx2", pOpt->ui.chb07Tx2->isChecked());
                    settings.setValue("chb07Tx3", pOpt->ui.chb07Tx3->isChecked());
                    settings.setValue("chb07Tx4", pOpt->ui.chb07Tx4->isChecked());
                    settings.setValue("chb07Tx5", pOpt->ui.chb07Tx5->isChecked());
                    settings.setValue("chb07Tx6", pOpt->ui.chb07Tx6->isChecked());
                    pGraph->pGl->pPanOpt->writeSettings(&settings);
#ifdef Q_OS_WIN
                    pPanel->writeSettings(&settings);
#endif
                    pSmeter->saveSettings(&settings);
                    pMem->writeSettings(&settings);
                    settings.setValue("CalibrationPath", pathTmp);
                    settings.setValue("waveFileDefaultPath", pOpt->getWaveFilesDirLocation());
                    pGraph->pGl->writeSettings(&settings);
                    settings.setValue("GenTx", isGenTx);
                    settings.setValue("TxDelay", pOpt->ui.sbPaTxDelayValue->value());   // UCP 58
                    settings.setValue("Speaker", ui->pbSpk->isChecked());               // UCP 43
                    settings.setValue("VolumeVoiceTxValue", pOpt->ui.sbVoiceVolumeTx->value());
                settings.endGroup();
                return true;
}

void MicronSDR::readSettings()
{
    qDebug() << "MicronSDR: readSettings()";
    // while the settings are read, controls retune (e.g. the frequency calibration spin box):
    // no band switching, no frequency group memory over the band's saved mode and filters (the
    // group memory was loaded here and replaced the saved mode); selectBand at the end applies
    bandLiveBusy = true;
    QSettings settings(QDir::homePath()+"/MicronSDR/Options.ini", QSettings::IniFormat);
    QSettings setSunSDR(QDir::homePath()+"/MicronSDR/SunSDR.ini",  QSettings::IniFormat);
    QString Str;
    float Val;
    setSunSDR.beginGroup("SunSDR");
        setSunSDR.beginGroup("FileVersion_1_0_0");
            CalibrateLevel[0] = setSunSDR.value("CalibrationPreamp0", 0).toFloat();
            CalibrateLevel[1] = setSunSDR.value("CalibrationPreamp1", 0).toFloat();
            CalibrateLevel[2] = setSunSDR.value("CalibrationPreamp2", 0).toFloat();
            CalibrateLevel[3] = setSunSDR.value("CalibrationPreamp3", 0).toFloat();
            CalibrateLevel[4] = setSunSDR.value("CalibrationPreamp4", 0).toFloat();
            CalibrateFreq = setSunSDR.value("CalibrationFreq", 1.0).toDouble();
            pOpt->ui.sbTestFreq->setValue(qBound(500000, setSunSDR.value("CalibTestFreq", 10000000).toInt(), 30000000));
            // Power correction, % of Drive per band (100 = none). The old dB values
            // ("PowerCorrection..." keys) are not used.
            for(int b = BAND160M; b <= HAM_LAST_BAND; b++)
            {
                int pct = qBound(0, setSunSDR.value(QString("PowerPct%1").arg(b), 100).toInt(), 100);
                powerPct[b] = pct;
                pOpt->SetPowerCorrection((BAND_MODE)b, pct);
            }
            {
                // Drive per band (before: one Drive for all and the Tone level for TONE)
                const int old = qBound(0, QSettings(QDir::homePath() + "/MicronSDR/Options.ini", QSettings::IniFormat)
                                              .value("MainWindow/slDrive", 40).toInt(), 99);
                const int oldTone = qBound(0, setSunSDR.value("ToneLevel", 50).toInt(), 99);
                for(int b = 0; b <= BAND_COUNT; b++)
                {
                    driveBand[b] = qBound(0, setSunSDR.value(QString("Drive%1").arg(b), old).toInt(), 99);
                    toneBand[b] = qBound(0, setSunSDR.value(QString("Tone%1").arg(b), oldTone).toInt(), 99);
                }
                driveTone = setSunSDR.value("DriveTone", false).toBool();
                driveSlot = -1;
            }
            pOpt->ui.sbSmeterCal->setValue(qBound(-30.0, setSunSDR.value("SmeterCal", 0.0).toDouble(), 30.0));
            smeterCal = pOpt->ui.sbSmeterCal->value();
            if(!setSunSDR.contains("SmeterCalBlock1024"))
            {
                // once: the S-meter block was the old "RX buffer size" (256 .. 4096, it shifted the
                // reading by 10 lg(block)); now it is always 1024 - the calibration is moved so
                // the meter reads as before
                const int idx = settings.value("OptionsWindow/cbRxDspBufSize", 3).toInt();
                const int oldBlk = 256 << qBound(0, idx, 4);
                const double d = -10.0 * log10(1024.0 / oldBlk);
                pOpt->ui.sbSmeterCal->setValue(qBound(-30.0, smeterCal + d, 30.0));
                smeterCal = pOpt->ui.sbSmeterCal->value();
                setSunSDR.setValue("SmeterCal", smeterCal);
                setSunSDR.setValue("SmeterCalBlock1024", true);
                settings.remove("OptionsWindow/cbRxDspBufSize");
                settings.remove("OptionsWindow/cbTxDspBufSize");
                qDebug() << "S-meter: block" << oldBlk << "-> 1024, calibration moved by" << d << "dB to" << smeterCal;
            }
            pOpt->ui.chbSmeterAvg->setChecked(setSunSDR.value("SmeterAvg", true).toBool());
            smeterAvg = pOpt->ui.chbSmeterAvg->isChecked();
            pOpt->ui.chbAttComp->setChecked(setSunSDR.value("AttLnaComp", false).toBool());
            attComp = pOpt->ui.chbAttComp->isChecked();
            pOpt->ui.sbLnaLevel->setValue(qBound(0, setSunSDR.value("LnaLevel", 10).toInt(), 30));
            lnaLevel = pOpt->ui.sbLnaLevel->value();
            attTargetOnScale();
            volatile double tmpDValue = setSunSDR.value("LevelOutVoltage", 2.2).toDouble();
            if(tmpDValue < 0.1 || tmpDValue > 8.0)
            {
                qWarning() << "MicronSDR: readSettings(): LevelOutVoltage = " << tmpDValue;
                tmpDValue = 1.0;
            }
            else
                qDebug() << "MicronSDR: readSettings(): LevelOutVoltage = " << tmpDValue;
            ChangedScardUotVoltage(tmpDValue);
            volatile int tmpIValue = 0;     // (the TX IQ image rejection settings are removed)

            tmpIValue = setSunSDR.value("DdsOscIndex", 1).toInt();
            pOpt->ui.cbDdsOsc->setCurrentIndex(tmpIValue);
            bool tmpBValue = setSunSDR.value("XvtrxEnable", false).toBool();
            pOpt->ui.chbXvtrxEnable->setChecked(tmpBValue);
            onXvtrxEnable(tmpBValue);
            pOpt->onEnableXvtrx(tmpBValue);

            tmpIValue = setSunSDR.value("cbXvtrxAntTx", 0).toInt();
            pOpt->ui.cbXvtrxAntTx->setCurrentIndex(tmpIValue);

            tmpIValue = setSunSDR.value("cbXvtrxAntRx", 0).toInt();
            pOpt->ui.cbXvtrxAntRx->setCurrentIndex(tmpIValue);

            tmpDValue = setSunSDR.value("sbVhfOsc", 120.0).toDouble();
            if(tmpDValue < 100 || tmpDValue > 140)
            {
                qWarning() << "MicronSDR: readSettings(): sbVhfOsc = " << tmpDValue;
                tmpDValue = 120;
            }
            pOpt->ui.sbVhfOsc->setValue(tmpDValue);
            pSdrCtrl->setVhfOsc(tmpDValue*1000000);

            tmpDValue = setSunSDR.value("sbUhfOsc", 409.6).toDouble();
            if(tmpDValue < 390 || tmpDValue > 420)
            {
                qWarning() << "MicronSDR: readSettings(): sbUhfOsc = " << tmpDValue;
                tmpDValue = 409.6;
            }
            pOpt->ui.sbUhfOsc->setValue(tmpDValue);
            pSdrCtrl->setUhfOsc(tmpDValue*1000000);

            tmpDValue = setSunSDR.value("sb2mSm", pOpt->ui.sb2mSm->value()).toDouble();
             if(tmpDValue < -40 || tmpDValue > 40)
                 tmpDValue = 0;
             pOpt->ui.sb2mSm->setValue(tmpDValue);
             onSm2mCorr(tmpDValue);

             tmpDValue = setSunSDR.value("sb07mSm", pOpt->ui.sb07mSm->value()).toDouble();
             if(tmpDValue < -40 || tmpDValue > 40)
                 tmpDValue = 0;
             pOpt->ui.sb07mSm->setValue(tmpDValue);
             onSm07mCorr(tmpDValue);
        setSunSDR.endGroup();
    setSunSDR.endGroup();
    settings.beginGroup("MainWindow");
        pSM->move(settings.value("SMPosition", QPoint(300, 300)).toPoint());
        pSM->setSettings(settings.value("Smeter_options", false));
        ui->pbSm->setChecked(settings.value("SM_Enable", false).toBool());
        paOn = settings.value("PA", true).toBool();
        OnShowSM(ui->pbSm->isChecked());

        MainWindowSize = settings.value("Size", QSize(900, 500)).toSize();
        MainWindowPos = settings.value("Position", QPoint(200, 200)).toPoint();
        if(settings.value("FullScreen", 0).toBool())
        {
            setProperty("fsActive", true);      // v343: no non-client area (nativeEvent)
            setProperty("fsWasMax", settings.value("Maximized", 0).toBool());
            this->showFullScreen();
        }
        else
        {
            if(settings.value("Maximized", 0).toBool())
            {
                this->showMaximized();
            }
            else
            {
                this->showNormal();
            }
            MainWindowSize = settings.value("Size", QSize(900, 500)).toSize();
            resize(MainWindowSize);
            move(MainWindowPos);
        }
        tmpIValue = settings.value("CwPitch", 750).toInt();
        if(tmpIValue < 50 || tmpIValue > 2500)
        {
            qWarning() << "MicronSDR: readSettings(): CwPitch = " << tmpIValue;
            tmpIValue = 750;
        }
        OnPitch(tmpIValue);

        {
            QStringList l = settings.value("TuneLiveStep", "").toString().split(",");
            for(int k = 0; k < MODE_GROUPS; k++)
            {
                int v = (k < l.size()) ? l.at(k).toInt() : -1;
                liveStep[k] = (k < l.size() && v >= 0 && v <= 18) ? v : -1;
            }
        }
        curZone = -1;                           // set by selectBand at the end
        tmpIValue = settings.value("MainStep", 4).toInt();
        if(tmpIValue < 0 || tmpIValue > 18)
        {
            qWarning() << "MicronSDR: readSettings(): MainStep = " << tmpIValue;
            tmpIValue = 4;
        }
        OnStepChanged(tmpIValue);


        tmpIValue = settings.value("FilterID", 4).toInt();
        if(tmpIValue < 0 || tmpIValue > 8)
        {
            qWarning() << "MicronSDR: readSettings(): FilterID = " << tmpIValue;
            tmpIValue = 4;
        }
        pFiltBut->button(tmpIValue)->setChecked(true);

        tmpBValue = settings.value("pbSplit", false).toBool();
        ui->pbSplit->setChecked(tmpBValue);
        OnSplit(tmpBValue);
        tmpBValue = settings.value("pbLock", false).toBool();
        ui->pbLock->setChecked(tmpBValue);
        OnLock(tmpBValue);

        tmpIValue = settings.value("slMonVolume", 50).toInt();
        if(tmpIValue < 0 || tmpIValue > 60)
        {
            qWarning() << "MicronSDR: readSettings(): slMonVolume = " << tmpIValue;
            tmpIValue = 50;
        }
        OnMonVolume(tmpIValue);

        tmpIValue = settings.value("slDrive", 40).toInt();
        if(tmpIValue < 0 || tmpIValue > 10000)
        {
            qWarning() << "MicronSDR: readSettings(): slDrive = " << tmpIValue;
            tmpIValue = 40;
        }
        // the Drive / Tone of the band of the TX frequency (per band, loaded with the calibration)
        setDriveTarget(driveTone);

        tmpIValue = settings.value("slMic", 30).toInt();
        if(tmpIValue < 0 || tmpIValue > 70)
        {
            qWarning() << "MicronSDR: readSettings(): slMic = " << tmpIValue;
            tmpIValue = 30;
        }
        OnMic(tmpIValue);

        IsUtcTime = settings.value("UtcTime", 0).toBool();
        ui->pbLpan->setChecked(settings.value("L_Pannel", false).toBool());
        OnLpanel(ui->pbLpan->isChecked());

        tmpIValue = settings.value("Preamp", 0).toInt();
        if(tmpIValue < 0 || tmpIValue > ATT_AUTO_INDEX)
        {
            qWarning() << "MicronSDR: readSettings(): Preamp = " << tmpIValue;
            tmpIValue = 0;
        }
        // LNA: its own setting (older settings: the former "+10dB" ATT = 0 dB + LNA)
        setAttIndex(tmpIValue, settings.contains("Lna") ? (settings.value("Lna", false).toBool() ? 1 : 0) : -1);

        tmpIValue = settings.value("Agc", 2).toInt();
        if(tmpIValue < 0 || tmpIValue > 4)
        {
            qWarning() << "MicronSDR: readSettings(): Agc = " << tmpIValue;
            tmpIValue = 2;
        }
        pMenuAgc->actions().at(tmpIValue)->setChecked(true);
        OnAgcChanged(pMenuAgc->actions().at(tmpIValue));
        pDsp->SetRxAgc((AGCMODE)tmpIValue);

        EqTxOn = settings.value("EqTxOn", false).toBool();
        EqRxOn = settings.value("EqRxOn", false).toBool();
        ui->pbEqRx->setChecked(true);
        if(EqRxOn)
        {
            ui->pbEqOn->setChecked(true);
            OnEqOn(true);
        }

        tmpIValue = settings.value("TxEq400Hz", 0).toInt();
        if(tmpIValue < -15 || tmpIValue > 15)
        {
            qWarning() << "MicronSDR: readSettings(): TxEq400Hz = " << tmpIValue;
            tmpIValue = 0;
        }
        ui->slTxEq400->setValue(tmpIValue);

        tmpIValue = settings.value("TxEq1k5Hz", 0).toInt();
        if(tmpIValue < -15 || tmpIValue > 15)
        {
            qWarning() << "MicronSDR: readSettings(): TxEq1k5Hz = " << tmpIValue;
            tmpIValue = 0;
        }
        ui->slTxEq1k5->setValue(tmpIValue);

        tmpIValue = settings.value("TxEq6kHz", 0).toInt();
        if(tmpIValue < -15 || tmpIValue > 15)
        {
            qWarning() << "MicronSDR: readSettings(): TxEq6kHz = " << tmpIValue;
            tmpIValue = 0;
        }
        ui->slTxEq6k->setValue(tmpIValue);

        tmpIValue = settings.value("RxEq400Hz", 0).toInt();
        if(tmpIValue < -15 || tmpIValue > 15)
        {
            qWarning() << "MicronSDR: readSettings(): RxEq400Hz = " << tmpIValue;
            tmpIValue = 0;
        }
        ui->slRxEq400->setValue(tmpIValue);

        tmpIValue = settings.value("RxEq1k5Hz", 0).toInt();
        if(tmpIValue < -15 || tmpIValue > 15)
        {
            qWarning() << "MicronSDR: readSettings(): RxEq1k5Hz = " << tmpIValue;
            tmpIValue = 0;
        }
        ui->slRxEq1k5->setValue(tmpIValue);

        tmpIValue = settings.value("RxEq6kHz", 0).toInt();
        if(tmpIValue < -15 || tmpIValue > 15)
        {
            qWarning() << "MicronSDR: readSettings(): RxEq6kHz = " << tmpIValue;
            tmpIValue = 0;
        }
        ui->slRxEq6k->setValue(tmpIValue);

        tmpIValue = settings.value("Rx1Vol", 70).toInt();
        if(tmpIValue < 0 || tmpIValue > 100)
        {
            qWarning() << "MicronSDR: readSettings(): Rx1Vol = " << tmpIValue;
            tmpIValue = 70;
        }
        ui->slRx1Vol->setValue(tmpIValue);
        pDsp->SetRx1Volume(tmpIValue);

        tmpIValue = settings.value("Rx2Vol", 70).toInt();
        if(tmpIValue < 0 || tmpIValue > 100)
        {
            qWarning() << "MicronSDR: readSettings(): Rx2Vol = " << tmpIValue;
            tmpIValue = 70;
        }
        ui->slRx2Vol->setValue(tmpIValue);

        tmpIValue = settings.value("Rx1Bal", 50).toInt();
        if(tmpIValue < 1 || tmpIValue > 100)
        {
            qWarning() << "MicronSDR: readSettings(): Rx1Bal = " << tmpIValue;
            tmpIValue = 50;
        }
        ui->slRx1Bal->setValue(tmpIValue);
        pDsp->SetRx1Balance(tmpIValue);

        tmpIValue = settings.value("Rx2Bal", 50).toInt();
        if(tmpIValue < 1 || tmpIValue > 100)
        {
            qWarning() << "MicronSDR: readSettings(): Rx2Bal = " << tmpIValue;
            tmpIValue = 50;
        }
        ui->slRx2Bal->setValue(tmpIValue);

        ui->pbSql->setChecked(settings.value("SqlOn", false).toBool());
        OnSql(ui->pbSql->isChecked());

        tmpIValue = settings.value("slSql", 0).toInt();
        if(tmpIValue < -160 || tmpIValue > 0)
        {
            qWarning() << "MicronSDR: readSettings(): slSql = " << tmpIValue;
            tmpIValue = -80;
        }
        ui->slSql->setValue(tmpIValue);
        OnSql(tmpIValue);
        ui->pbGate->setChecked(settings.value("GateOn", false).toBool());
        tmpIValue = settings.value("slGate", 0).toInt();
        if(tmpIValue < -165 || tmpIValue > 0)
        {
            qWarning() << "MicronSDR: readSettings(): slGate = " << tmpIValue;
            tmpIValue = 0;
        }
        OnGate(tmpIValue);

        tmpBValue = settings.value("CompOn", false).toBool();
        ui->pbComp->setChecked(tmpBValue);
        OnComp(tmpBValue);
        tmpIValue = settings.value("slComp", 0).toInt();
        if(tmpIValue < 0 || tmpIValue > 20)
        {
            qWarning() << "MicronSDR: readSettings(): slComp = " << tmpIValue;
            tmpIValue = 0;
        }
        OnComp(tmpIValue);

        tmpBValue = settings.value("CpdrOn", false).toBool();
        ui->pbCpdr->setChecked(tmpBValue);
        OnCpdr(tmpBValue);
        tmpIValue = settings.value("slCpdr", 0).toInt();
        if(tmpIValue < 0 || tmpIValue > 10)
        {
            qWarning() << "MicronSDR: readSettings(): slCpdr = " << tmpIValue;
            tmpIValue = 0;
        }
        OnCpdr(tmpIValue);

        tmpBValue = settings.value("OnRit", false).toBool();
        ui->pbRitOn->setChecked(tmpBValue);
        tmpIValue = settings.value("RitValue", 0).toInt();
        if(tmpIValue < -10000 || tmpIValue > 10000)
        {
            qWarning() << "MicronSDR: readSettings(): OnRit = " << tmpIValue;
            tmpIValue = 0;
        }
        ui->sbRit->setValue(tmpIValue);
        ui->sbXit->setValue(qBound(-10000, settings.value("XitValue", 0).toInt(), 10000));
        ui->pbXitOn->setChecked(settings.value("OnXit", false).toBool());
        pGraph->pGl->setXitValue(ui->sbXit->value());
        pGraph->pGl->setXit(ui->pbXitOn->isChecked());

        ui->chbBreakIn->setChecked(settings.value("BreakIn", true).toBool());
        onBreakIn(ui->chbBreakIn->checkState());

        ui->pbMon->setChecked(settings.value("CwMonitor", false).toBool());
        ui->pbDup->setChecked(settings.value("Duplex", true).toBool());

        tmpIValue = settings.value("CwDelay", 25).toInt();
        if(tmpIValue < 10 || tmpIValue > 5000)
        {
            qWarning() << "MicronSDR: readSettings(): CwDelay = " << tmpIValue;
            tmpIValue = 25;
        }
        ui->sbCwDelay->setValue(tmpIValue);

        tmpIValue = settings.value("slSpectrumRate", 10).toInt();
        if(tmpIValue < 1 || tmpIValue > 31)
        {
            qWarning() << "MicronSDR: readSettings(): slSpectrumRate = " << tmpIValue;
            tmpIValue = 10;
        }
        ui->slSr->setValue(tmpIValue);

        tmpIValue = settings.value("slWfallRate", 10).toInt();
        if(tmpIValue < 1 || tmpIValue > 100)
        {
            qWarning() << "MicronSDR: readSettings(): slWfallRate = " << tmpIValue;
            tmpIValue = 10;
        }
        ui->slWr->setValue(tmpIValue);
        pMenuFreqUpDown->clear();
        tmpIValue = settings.value("MenuFrequencyMemory_checked_index", 0).toInt();
        if(pFupDownAct->actions().count()!= 0)
            pFupDownAct->actions().at(tmpIValue)->setChecked(true);

        QPoint tmpPoint = settings.value("BandFilter", QPoint(300, 1000)).toPoint();
        pGraph->pGl->SetBandFilter(tmpPoint.x(), tmpPoint.y());
        tmpIValue = settings.value("Filter", 0).toInt();
        if(tmpIValue < -96000 || tmpIValue > 96000)
        {
            qWarning() << "MicronSDR: readSettings(): Filter = " << tmpIValue;
            tmpIValue = 0;
        }
        FilterPosFreq = tmpIValue;
        pGraph->pGl->SetFilter(FilterPosFreq);

        tmpIValue = settings.value("Pitch", 750).toInt();
        if(tmpIValue < 50 || tmpIValue > 2500)
        {
            qWarning() << "MicronSDR: readSettings(): Pitch = " << tmpIValue;
            tmpIValue = 750;
        }
        pGraph->pGl->SetPitch(tmpIValue);

        tmpIValue = settings.value("Frequency", 1700000).toInt();
        if(tmpIValue < 0 || tmpIValue > 440000000)
        {
            qWarning() << "MicronSDR: readSettings(): Frequency = " << tmpIValue;
            tmpIValue = 1700000;
        }
        SetFreq(tmpIValue);

        tmpIValue = settings.value("VfoB", 7050000).toInt();
        if(tmpIValue < 0 || tmpIValue > 440000000)
        {
            qWarning() << "MicronSDR: readSettings(): VfoB = " << tmpIValue;
            tmpIValue = 7050000;
        }
        splitOpt = settings.value("GraphSplitterPos", Splitter->saveState()).toByteArray();
        if(Splitter->count() >= 2)
            Splitter->restoreState(splitOpt);
        Splitter->setHandleWidth(1);    // v377: restoreState brings back the saved handle width (4 px)
        ui->pbMemPan->setChecked(settings.value("MemPanel", true).toBool());
        if(pbCWM)
            pbCWM->setChecked(settings.value("CwPanel", false).toBool());
        cwButtonsUi();                  // CWO / CWM: in CW only
        if(pbCWD)
            pbCWD->setChecked(settings.value("CwdPanel", false).toBool());
        if(pbRTD && settings.value("RtdPanel", false).toBool())
        {
            // after the band settings are in (RTD takes the receiver to DIGU with its filter)
            QTimer::singleShot(1500, this, [this]() {
                if(!pbRTD)
                    return;
                rtdByCode = true;
                pbRTD->setChecked(true);
                rtdByCode = false;
            });
        }
        OnMemPanel(ui->pbMemPan->isChecked());

        tmpDValue = settings.value("panTxScale", 140.0).toDouble();
        if(tmpDValue < 10.0 || tmpDValue > 200.0)
        {
            qWarning() << "MicronSDR: readSettings(): panTxScale = " << tmpDValue;
            tmpDValue = 100.0;
        }
        panTxScale = tmpDValue;
        tmpDValue = settings.value("panTxOffset", -100.0).toDouble();
        if(tmpDValue < -200 || tmpDValue > 50.0)
        {
            qWarning() << "MicronSDR: readSettings():   = " << tmpDValue;
            tmpDValue = -100.0;
        }
        panTxOffset = tmpDValue;

        settings.beginGroup("BandOptions");
        tmpIValue = settings.value("CurrentBand", BAND160M).toInt();
        if(tmpIValue < 0 || tmpIValue > 13)
        {
            qWarning() << "MicronSDR: readSettings(): CurrentBand = " << tmpIValue;
            tmpIValue = 0;
        }
        CurrentBandIndex = tmpIValue;
        crBand = tmpIValue;
        for(int iBand = 0; iBand < NUM_BANDS; iBand++)
        {
            int TmpBandFreq = 0;
            if(iBand == BAND160M) TmpBandFreq = BPF160_START;
            if(iBand == BAND80M)  TmpBandFreq = BPF80_START;
            if(iBand == BAND60M)  TmpBandFreq = BPF60_START;
            if(iBand == BAND40M)  TmpBandFreq = BPF40_START;
            if(iBand == BAND30M)  TmpBandFreq = BPF30_START;
            if(iBand == BAND20M)  TmpBandFreq = BPF20_START;
            if(iBand == BAND17M)  TmpBandFreq = BPF17_START;
            if(iBand == BAND15M)  TmpBandFreq = BPF15_START;
            if(iBand == BAND12M)  TmpBandFreq = BPF12_START;
            if(iBand == BAND10M)  TmpBandFreq = BPF10_START;
            if(iBand == BAND6M)   TmpBandFreq = BPF6_START;
            if(iBand == BAND2M)   TmpBandFreq = BPF2_START;
            if(iBand == BAND07M)  TmpBandFreq = BPF07_START;
            if(iBand == BANDGEN)  TmpBandFreq = BPF160_START;

            Str.setNum(iBand);
                settings.beginGroup("Band" + Str);
                    tmpIValue = settings.value("CurrentMode", 0).toInt();
                    if(tmpIValue < 0 || tmpIValue > 11)
                    {
                        qWarning() << "MicronSDR: readSettings(): Band" + Str +": CurrentMode = " << tmpIValue;
                        tmpIValue = 0;
                    }
                    if(tmpIValue == DRM)            // DRM removed: AM instead
                        tmpIValue = AM;
                    OptBands[iBand].CurrentModeIndex = tmpIValue;

                    tmpIValue = settings.value("BandFreq", TmpBandFreq).toInt();
                    switch((BAND_MODE)iBand)
                    {
                    case BAND160M:
                        if(tmpIValue < BPF160_START || tmpIValue > BPF160_END)
                        {
                            qWarning() << "MicronSDR: readSettings(): Band160: BandFreq = " << tmpIValue;
                            tmpIValue = BPF160_START;
                        }
                        break;
                    case BAND80M:
                        if(tmpIValue < BPF80_START || tmpIValue > BPF80_END)
                        {
                            qWarning() << "MicronSDR: readSettings(): Band80: BandFreq = " << tmpIValue;
                            tmpIValue = BPF80_START;
                        }
                        break;
                    case BAND60M:
                        if(tmpIValue < BPF60_START || tmpIValue > BPF60_END)
                        {
                            qWarning() << "MicronSDR: readSettings(): Band60: BandFreq = " << tmpIValue;
                            tmpIValue = BPF60_START;
                        }
                        break;
                    case BAND40M:
                        if(tmpIValue < BPF40_START || tmpIValue > BPF40_END)
                        {
                            qWarning() << "MicronSDR: readSettings(): Band40: BandFreq = " << tmpIValue;
                            tmpIValue = BPF40_START;
                        }
                        break;
                    case BAND30M:
                        if(tmpIValue < BPF30_START || tmpIValue > BPF30_END)
                        {
                            qWarning() << "MicronSDR: readSettings(): Band30: BandFreq = " << tmpIValue;
                            tmpIValue = BPF30_START;
                        }
                        break;
                    case BAND20M:
                        if(tmpIValue < BPF20_START || tmpIValue > BPF20_END)
                        {
                            qWarning() << "MicronSDR: readSettings(): Band20: BandFreq = " << tmpIValue;
                            tmpIValue = BPF20_START;
                        }
                        break;
                    case BAND17M:
                        if(tmpIValue < BPF17_START || tmpIValue > BPF17_END)
                        {
                            qWarning() << "MicronSDR: readSettings(): Band17: BandFreq = " << tmpIValue;
                            tmpIValue = BPF17_START;
                        }
                        break;
                    case BAND15M:
                        if(tmpIValue < BPF15_START || tmpIValue > BPF15_END)
                        {
                            qWarning() << "MicronSDR: readSettings(): Band15: BandFreq = " << tmpIValue;
                            tmpIValue = BPF15_START;
                        }
                        break;
                    case BAND12M:
                        if(tmpIValue < BPF12_START || tmpIValue > BPF12_END)
                        {
                            qWarning() << "MicronSDR: readSettings(): Band12: BandFreq = " << tmpIValue;
                            tmpIValue = BPF12_START;
                        }
                        break;
                    case BAND10M:
                        if(tmpIValue < BPF10_START || tmpIValue > BPF10_END)
                        {
                            qWarning() << "MicronSDR: readSettings(): Band10: BandFreq = " << tmpIValue;
                            tmpIValue = BPF10_START;
                        }
                        break;
                    case BAND6M:
                        if(tmpIValue < BPF6_START || tmpIValue > BPF6_END)
                        {
                            qWarning() << "MicronSDR: readSettings(): Band6: BandFreq = " << tmpIValue;
                            tmpIValue = BPF6_START;
                        }
                        break;
                    case BAND2M:
                        if(tmpIValue < BPF2_START || tmpIValue > BPF2_END)
                        {
                            qWarning() << "MicronSDR: readSettings(): Band2: BandFreq = " << tmpIValue;
                            tmpIValue = BPF2_START;
                        }
                        break;
                    case BAND07M:
                        if(tmpIValue < BPF07_START || tmpIValue > BPF07_END)
                        {
                            qWarning() << "MicronSDR: readSettings(): Band07: BandFreq = " << tmpIValue;
                            tmpIValue = BPF07_START;
                        }
                        break;
                    case BANDGEN:
                        if(tmpIValue < 1000000 || tmpIValue > 440000000)
                        {
                            qWarning() << "MicronSDR: readSettings(): Band60: BandFreq = " << tmpIValue;
                            tmpIValue = BPF160_START;
                        }
                        break;
                    default:
                        if(tmpIValue < 1000000 || tmpIValue > 440000000)
                        {
                            qWarning() << "MicronSDR: readSettings(): Band?: BandFreq = " << tmpIValue;
                            tmpIValue = BPF160_START;
                        }
                        break;
                    }
                    OptBands[iBand].MainFreq = tmpIValue;
                    tmpIValue = settings.value("Pitch", 750).toInt();
                    if(tmpIValue < 50 || tmpIValue > 2500)
                    {
                        qWarning() << "MicronSDR: readSettings(): Pitch = " << tmpIValue;
                        tmpIValue = 750;
                    }
                    OptBands[iBand].Pitch = tmpIValue;
                    tmpIValue = settings.value("slVolume", 70).toInt();
                    if(tmpIValue < 0 || tmpIValue > 100)
                    {
                        qWarning() << "MicronSDR: readSettings(): slVolume = " << tmpIValue;
                        tmpIValue = 70;
                    }
                    OptBands[iBand].Volume = tmpIValue;
                    // RF slider (AGC input, 0 .. -60 dB). Older settings: slAgc = the maximum
                    // AGC gain of the band (-20 .. 120 dB) -> RF = slAgc - 120 (the default
                    // max gain), so the sound stays as it was
                    if(settings.contains("RfAtt"))
                        tmpIValue = settings.value("RfAtt", 0).toInt();
                    else
                        tmpIValue = settings.value("slAgc", 120).toInt() - 120;
                    OptBands[iBand].RfGain = qBound((int)RF_ATT_MIN, (int)tmpIValue, 0);

                    for(int iMode = 0; iMode < NUM_MODES; iMode++)
                    {
                        Str.setNum(iMode);
                        settings.beginGroup("Mode" + Str);
                            tmpIValue = settings.value("PreampIndex", 0).toInt();
                            if(tmpIValue < 0 || tmpIValue > 4)
                            {
                                qWarning() << "MicronSDR: readSettings(): PreampIndex = " << tmpIValue;
                                tmpIValue = 0;
                            }
                            OptBands[iBand].Mode[iMode].cbPreampIndex = tmpIValue;

                            tmpIValue = settings.value("AgcIndex", 1).toInt();
                            if(tmpIValue < 0 || tmpIValue > 4)
                            {
                                qWarning() << "MicronSDR: readSettings(): AgcIndex = " << tmpIValue;
                                tmpIValue = 1;
                            }
                            OptBands[iBand].Mode[iMode].cbAgcIndex = tmpIValue;
                            OptBands[iBand].Mode[iMode].BinEnable = settings.value("BinEnable", false).toBool();
                            OptBands[iBand].Mode[iMode].NrEnable = settings.value("NrEnable", false).toBool();
                            OptBands[iBand].Mode[iMode].AnfEnable = settings.value("AnfEnable", false).toBool();
                            OptBands[iBand].Mode[iMode].Nb1Enable = settings.value("Nb1Enable", false).toBool();
                            OptBands[iBand].Mode[iMode].Nb2Enable = settings.value("Nb2Enable",false).toBool();
                            OptBands[iBand].Mode[iMode].SqlEnable = settings.value("SqlEnable", false).toBool();
                            tmpIValue = settings.value("SqlValue", 0).toInt();
                            if(tmpIValue < -165 || tmpIValue > 0)
                            {
                                qWarning() << "MicronSDR: readSettings(): SqlValue = " << tmpIValue;
                                tmpIValue = 0;
                            }
                            OptBands[iBand].Mode[iMode].SqlValue = tmpIValue;
                            OptBands[iBand].Mode[iMode].GateEnable = settings.value("GateEnable", false).toBool();
                            tmpIValue = settings.value("GateValue", 0).toInt();
                            if(tmpIValue < -165 || tmpIValue > 0)
                            {
                                qWarning() << "MicronSDR: readSettings(): GateValue = " << tmpIValue;
                                tmpIValue = 0;
                            }
                            OptBands[iBand].Mode[iMode].GateValue = tmpIValue;
                                OptBands[iBand].Mode[iMode].CompEnable = settings.value("CompEnable", false).toBool();
                            tmpIValue = settings.value("CompValue", 0).toInt();
                            if(tmpIValue < 0 || tmpIValue > 20)
                            {
                                qWarning() << "MicronSDR: readSettings(): CompValue = " << tmpIValue;
                                tmpIValue = 0;
                            }
                            OptBands[iBand].Mode[iMode].CompValue = tmpIValue;
                            OptBands[iBand].Mode[iMode].CpdrEnable = settings.value("CpdrEnable", false).toBool();
                            tmpIValue = settings.value("CpdrValue", 0).toInt();
                            if(tmpIValue < 0 || tmpIValue > 10)
                            {
                                qWarning() << "MicronSDR: readSettings(): CpdrValue = " << tmpIValue;
                                tmpIValue = 0;
                            }
                            OptBands[iBand].Mode[iMode].CpdrValue = tmpIValue;
                            tmpIValue = settings.value("FilterIndex", 4).toInt();
                            if(tmpIValue < 0 || tmpIValue > 8)
                            {
                                qWarning() << "MicronSDR: readSettings(): FilterIndex = " << tmpIValue;
                                tmpIValue = 4;
                            }
                            OptBands[iBand].Mode[iMode].FilterIndex = tmpIValue;
                            tmpIValue  = settings.value("VarFilterH", 1000).toInt();
                            if(tmpIValue < -20000 || tmpIValue > 20000)
                            {
                                qWarning() << "MicronSDR: readSettings(): VarFilterH = " << tmpIValue;
                                tmpIValue = 1000;
                            }
                            OptBands[iBand].Mode[iMode].VarFilterH  = tmpIValue;
                            tmpIValue  = settings.value("VarFilterL", -1000).toInt();
                            if(tmpIValue < -20000 || tmpIValue > 20000)
                            {
                                qWarning() << "MicronSDR: readSettings(): VarFilterL = " << tmpIValue;
                                tmpIValue = 1000;
                            }
                            OptBands[iBand].Mode[iMode].VarFilterL  = tmpIValue;
                        settings.endGroup();
                    }
                settings.endGroup();
            }
        settings.endGroup();
        // tuning memories; a band button never saved yet: its last frequency and mode
        for(int b = 0; b < BAND_COUNT; b++)
            rx2Mem[b] = settings.value(QString("Rx2MemBand%1").arg(b), 0).toInt();
        rx2LastBand = settings.value("Rx2LastBand", -1).toInt();
        qDebug() << "MicronSDR: readSettings: bands loaded, band" << CurrentBandIndex << "mode" << OptBands[CurrentBandIndex].CurrentModeIndex;
        for(int b = 0; b < BAND_COUNT; b++)
        {
            memFromString(btnMem[b], settings.value(QString("TuneMemBand%1").arg(b), "").toString());
            if(btnMem[b].freq == 0)
            {
                btnMem[b].freq = OptBands[b].MainFreq;
                btnMem[b].mode = OptBands[b].CurrentModeIndex;
            }
        }
        for(int i = 0; i < SWL_BANDS; i++)
            memFromString(swlMem[i], settings.value(QString("TuneMemSwl%1").arg(i), "").toString());
        quickMem.clear();                   // v340: the quick memories
        for(const QString &e : settings.value("QuickMemories").toStringList())
        {
            TuneMem m;
            clearMem(m);
            memFromString(m, e);
            if(m.freq > 0)
                quickMem.append(m);
        }
        rebuildQuickMem();
        slotMem.clear();
        for(const QString &e : settings.value("ModeMemories", "").toString().split(';', Qt::SkipEmptyParts))
        {
            const QStringList p = e.split(':');
            if(p.size() != 5)
                continue;
            SlotMem m;
            m.freq = p[1].toInt();
            m.filt = p[2].toInt();
            m.zoom = p[3].toDouble();
            m.zpos = p[4].toDouble();
            if(m.freq != 0)
                slotMem.insert(p[0].toInt(), m);
        }
        setSwlMode(settings.value("SwlMode", false).toBool());
        vfoBVal[0] = settings.value("vfoBval0", 7100000).toInt();
        vfoBVal[1] = settings.value("vfoBval1", 145500000).toInt();
        vfoBVal[2] = settings.value("vfoBval2", 433000000).toInt();
        pVfoB->setValue(vfoBVal[0]);

        numBandVfoB = settings.value("numBandVfoB", 0).toInt();
        if(numBandVfoB < 0 || numBandVfoB > 2)
        {
            qWarning() << "MicronSDR: readSettings(): numBandVfoB = " << numBandVfoB;
            numBandVfoB = 0;
        }
        if(numBandVfoB == 1)
        {
            pVfoB->setMinValue(BPF2_START);
            pVfoB->setMaxValue(BPF2_END);
        }
        else if(numBandVfoB == 2)
        {
            pVfoB->setMinValue(BPF07_START);
            pVfoB->setMaxValue(BPF07_END);
        }
        else
        {
            pVfoB->setMinValue(0);
            pVfoB->setMaxValue(65000000);
        }
        pVfoB->setValue(vfoBVal[numBandVfoB]);

    settings.endGroup();

    OnVolume(OptBands[CurrentBandIndex].Volume);
    OnAgc(OptBands[CurrentBandIndex].RfGain);

    settings.beginGroup("SmeterInMainWindow");
        tmpIValue = settings.value("TxType", 0).toInt();
        if(tmpIValue < 0 || tmpIValue > 2)
        {
            qWarning() << "MicronSDR: readSettings(): SmeterTxType = " << tmpIValue;
            tmpIValue = 0;
        }
        pSmeter->SetTxType(tmpIValue);
        tmpIValue = settings.value("RxType", 0).toInt();
        if(tmpIValue < 0 || tmpIValue > 2)
        {
            qWarning() << "MicronSDR: readSettings(): SmeterRxType = " << tmpIValue;
            tmpIValue = 0;
        }
        pSmeter->SetRxType(tmpIValue);
    settings.endGroup();

    settings.beginGroup("OptionsWindow");
        pOpt->move(settings.value("Position", QPoint(200, 200)).toPoint());

        int SDRPluginIndex = settings.value("SDRPluginIndex", 0).toInt();
        pOpt->ui.cbSdrType->setCurrentIndex(SDRPluginIndex);
        pOpt->onSdrTypeChanged(SDRPluginIndex);

        tmpIValue = settings.value("Audio_Driver", 0).toInt();
        if(tmpIValue < 0 || tmpIValue > 2)
        {
            qWarning() << "MicronSDR: readSettings(): Audio_Driver = " << tmpIValue;
            tmpIValue = 0;
        }
        pOpt->ui.cbPaDriver->setCurrentIndex(tmpIValue);
        tmpIValue = settings.value("Audio_Input", 0).toInt();
        if(tmpIValue < 0)
        {
            qWarning() << "MicronSDR: readSettings(): Audio_Input = " << tmpIValue;
            tmpIValue = 0;
        }
        {
            // by name when it is still there (the list now has mono microphones too)
            int byName = pOpt->ui.cbPaIn->findText(settings.value("Audio_InputName").toString());
            pOpt->ui.cbPaIn->setCurrentIndex(byName >= 0 ? byName : tmpIValue);
        }
        tmpIValue = settings.value("Audio_Output", 0).toInt();
        if(tmpIValue < 0)
        {
            qWarning() << "MicronSDR: readSettings(): Audio_Output = " << tmpIValue;
            tmpIValue = 0;
        }
        {
            int byName = pOpt->ui.cbPaOut->findText(settings.value("Audio_OutputName").toString());
            pOpt->ui.cbPaOut->setCurrentIndex(byName >= 0 ? byName : tmpIValue);
        }
        tmpIValue = settings.value("Audio_Channels", 0).toInt();
        if(tmpIValue < 0 || tmpIValue > 1)
        {
            qWarning() << "MicronSDR: readSettings(): Audio_Channels = " << tmpIValue;
            tmpIValue = 0;
        }
        pOpt->ui.cbPaChannels->setCurrentIndex(tmpIValue);
        tmpIValue = settings.value("Audio_BufferSize", 4).toInt();
        if(tmpIValue < 0 || tmpIValue > 4)
        {
            qWarning() << "MicronSDR: readSettings(): Audio_BufferSize = " << tmpIValue;
            tmpIValue = 0;
        }
        pOpt->ui.cbPaBufferSize->setCurrentIndex(tmpIValue);
        tmpIValue = settings.value("Audio_SampleRate", 0).toInt();
        if(tmpIValue < 0 || tmpIValue > 2)
        {
            qWarning() << "MicronSDR: readSettings(): Audio_SampleRate = " << tmpIValue;
            tmpIValue = 0;
        }
        pOpt->ui.cbPaSampleRate->setCurrentIndex(0);   // always 48 kHz (the option is hidden)
        tmpIValue = settings.value("Audio_Lattency", 0).toInt();
        if(tmpIValue < 0 || tmpIValue > 99)
        {
            qWarning() << "MicronSDR: readSettings(): Audio_Lattency = " << tmpIValue;
            tmpIValue = 0;
        }
        pOpt->ui.sbPaLattency->setValue(tmpIValue);
        pOpt->chbWasapiExclusive->setChecked(settings.value("Audio_WasapiExclusive", false).toBool());
        pOpt->sbRxMarginMs->setValue(qBound(8, settings.value("Audio_RxMarginMs", 32).toInt(), 100));
        {
            // the audio codec of Micron-TRX: set up at the next Start (SCP, 100 ms, the registers)
            const QSignalBlocker b1(pOpt->chbCodecMic), b2(pOpt->chbCodecSpk), b3(pOpt->chbCodecBoost);
            pOpt->chbCodecMic->setChecked(settings.value("Audio_CodecMic", false).toBool());
            pOpt->chbCodecSpk->setChecked(settings.value("Audio_CodecSpk", false).toBool());
            pOpt->chbCodecBoost->setChecked(settings.value("Audio_CodecBoost", false).toBool());
        }
        codecVolume = qBound(0, settings.value("Audio_CodecVolume", 50).toInt(), 100);
        codecMonVolume = qBound(0, settings.value("Audio_CodecMonVolume", 30).toInt(), 60);
        pOpt->sbCodecTrim->setValue(qBound(-40, settings.value("Audio_CodecTrim", 0).toInt(), 0));
        applyCodec();
        setVolTarget(settings.value("Audio_VolCodec", false).toBool());
        pOpt->sbAgcLookMs->setValue(qBound(2, settings.value("Rx_AgcLookAheadMs", 15).toInt(), 50));
        pOpt->leFdvCall->setText(settings.value("Fdv_Callsign", "").toString().toUpper().left(8));
        if(pPs)
        {
            pPs->setDelay(settings.value("PS_D", 30.10).toDouble(), settings.value("PS_DOk", false).toBool(),
                          settings.value("PS_Conj", -1).toInt());
            psAttAuto = settings.value("PS_AttAuto", true).toBool();
            pSdrCtrl->setPsAtt(psAttAuto, qBound(0, settings.value("PS_Att", 20).toInt(), 31));
            psAutoLoad = settings.value("PS_AutoLoad", false).toBool();
            pPs->setMode(settings.value("PS_Mode", (int)PsUnit::MODE_AUTO).toInt());
            pbPS->setChecked(settings.value("PS_On", false).toBool());
            updatePsButton();
        }
        pFdv->setCallsign(pOpt->leFdvCall->text());
        pFdvPanel->setText(settings.value("Fdv_Text", "").toString().left(60));
        pFdv->setText(pFdvPanel->text());
        {
            const QSignalBlocker b(pOpt->chbFdvFreeText);
            pOpt->chbFdvFreeText->setChecked(settings.value("Fdv_FreeText", false).toBool());
            pFdv->setTextMode(!pOpt->chbFdvFreeText->isChecked());
        }
        // PIRATE (read at the start only): no band limits for the transmitter in the whole range
        pirateTx = pOpt->leFdvCall->text().trimmed().toUpper() == "PIRATE";
        if(pirateTx)
            qDebug() << "MicronSDR: PIRATE - transmitting allowed everywhere";
        {
            const int fm = qBound(0, settings.value("Fdv_Mode", 0).toInt(), FdvUnit::MODES - 1);
            pFdv->setMode(fm);
            pAgFdv->actions().at(fm)->setChecked(true);
            ui->pbFDV->setToolTip(QString("FreeDV: %1 (the mode: the arrow)").arg(FdvUnit::modeName(fm)));
        }
        pOpt->sbQAgcMax->setValue(qBound(40, settings.value("Rx_AgcMaxGain", 120).toInt(), 140));
        pOpt->sbQAgcNoise->setValue(qBound(-40, settings.value("Rx_AgcNoiseLevel", -20).toInt(), -6));
        {
            double k = settings.value("Rx_AutoRfK", 999.0).toDouble();
            rfKValid = (k > -200.0 && k < 200.0);
            rfK = rfKValid ? k : 0.0;
        }
        pOpt->chbQAgcAutoRf->setChecked(settings.value("Rx_AutoRf", false).toBool());
        pOpt->chbQAgcNormNoise->setChecked(settings.value("Rx_AutoRfNormNoise", false).toBool());
        // AGC per mode group; older settings: the one global value for every group
        for(int k = 0; k < MODE_GROUPS; k++)
        {
            const QString p = QString("Rx_AgcGroup%1_").arg(k);
            agcGrp[k].maxGain = qBound(40, settings.value(p + "MaxGain", pOpt->sbQAgcMax->value()).toInt(), 140);
            agcGrp[k].noise = qBound(-40, settings.value(p + "Noise", pOpt->sbQAgcNoise->value()).toInt(), -6);
            agcGrp[k].lookMs = qBound(2, settings.value(p + "LookMs", pOpt->sbAgcLookMs->value()).toInt(), 50);
            agcGrp[k].autoRf = settings.value(p + "AutoRf", pOpt->chbQAgcAutoRf->isChecked()).toBool();
            agcGrp[k].norm = settings.value(p + "NormNoise", pOpt->chbQAgcNormNoise->isChecked()).toBool();
        }
        if(agcGrpNow >= 0)
            loadAgcGroup(agcGrpNow);
        tmpIValue = settings.value("Audio_MicInGain", 10).toInt();
        if(tmpIValue < -100 || tmpIValue > 100)      // negative gain allowed (as the spin box)
        {
            qWarning() << "MicronSDR: readSettings(): Audio_MicInGain = " << tmpIValue;
            tmpIValue = 0;
        }
        pOpt->ui.sbMicInGain->setValue(tmpIValue);
        pOpt->ui.chbLevEnable->setChecked(settings.value("LevelerOn", false).toBool());
        pOpt->ui.chbMonLimiter->setChecked(settings.value("MonLimiter", true).toBool());
        monLimiter = pOpt->ui.chbMonLimiter->isChecked();
        pOpt->ui.sbLevMaxGain->setValue(settings.value("LevelerMaxGain", pOpt->ui.sbLevMaxGain->value()).toInt());
        pOpt->ui.sbLevAttak->setValue(settings.value("LevelerAttack", pOpt->ui.sbLevAttak->value()).toInt());
        pOpt->ui.sbLevHang->setValue(settings.value("LevelerHang", pOpt->ui.sbLevHang->value()).toInt());
        OnMicInGain(tmpIValue);
        tmpIValue = settings.value("Audio_LineInGain", 100).toInt();
        if(tmpIValue < 0 || tmpIValue > 100)
        {
            qWarning() << "MicronSDR: readSettings(): Audio_LineInGain = " << tmpIValue;
            tmpIValue = 0;
        }
        pOpt->ui.sbLineInGain->setValue(tmpIValue);
        OnLineInGain(tmpIValue);
        pOpt->ui.chbVacEnable->setChecked(settings.value("Vac_Enable", false).toBool());
        
        tmpIValue = settings.value("Vac_Driver", 0).toInt();
        if(tmpIValue < 0 || tmpIValue > 1)
        {
            qWarning() << "MicronSDR: readSettings(): Vac_Driver = " << tmpIValue;
            tmpIValue = 0;
        }
        pOpt->ui.cbPaVacDriver->setCurrentIndex(tmpIValue);
        tmpIValue = settings.value("Vac_Input", 0).toInt();
        if(tmpIValue < 0)
        {
            qWarning() << "MicronSDR: readSettings(): Vac_Input = " << tmpIValue;
            tmpIValue = 0;
        }
        pOpt->ui.cbPaVacIn->setCurrentIndex(tmpIValue);
        tmpIValue = settings.value("Vac_Output", 0).toInt();
        if(tmpIValue < 0)
        {
            qWarning() << "MicronSDR: readSettings(): Vac_Output = " << tmpIValue;
            tmpIValue = 0;
        }
        pOpt->ui.cbPaVacOut->setCurrentIndex(tmpIValue);
        tmpIValue = settings.value("Vac_BufferSize", 2).toInt();
        if(tmpIValue < 0 || tmpIValue > 3)
        {
            qWarning() << "MicronSDR: readSettings(): Vac_BufferSize = " << tmpIValue;
            tmpIValue = 2;
        }
        pOpt->ui.cbPaVacBufferSize->setCurrentIndex(tmpIValue);
        tmpIValue = settings.value("Vac_SampleRate", 3).toInt();
        if(tmpIValue < 0 || tmpIValue > 6)
        {
            qWarning() << "MicronSDR: readSettings(): Vac_SampleRate = " << tmpIValue;
            tmpIValue = 3;
        }
        pOpt->ui.cbPaVacSampleRate->setCurrentIndex(tmpIValue);
        tmpIValue = settings.value("Vac_Lattency", 0).toInt();
        if(tmpIValue < 0 || tmpIValue > 99)
        {
            qWarning() << "MicronSDR: readSettings(): Vac_Lattency = " << tmpIValue;
            tmpIValue = 0;
        }
        pOpt->ui.sbPaVacLattency->setValue(tmpIValue);
        tmpIValue = settings.value("Vac_TxGain", 0).toInt();
        if(tmpIValue < -45 || tmpIValue > 50)
        {
            qWarning() << "MicronSDR: readSettings(): Vac_TxGain = " << tmpIValue;
            tmpIValue = 0;
        }
        pOpt->ui.sbVacTxGain->setValue(tmpIValue);
        tmpIValue = settings.value("Vac_RxGain", 0).toInt();
        if(tmpIValue < -45 || tmpIValue > 20)
        {
            qWarning() << "MicronSDR: readSettings(): Vac_RxGain = " << tmpIValue;
            tmpIValue = 0;
        }
        pOpt->ui.sbVacRxGain->setValue(tmpIValue);

        pOpt->ui.sbNrTaps->setValue(settings.value("NR_Taps", 45).toInt());
        {
            // the NR (v385): its method and the settings of the three, global ([NR], NrSettings.h)
            QSettings ns(QDir::homePath() + "/MicronSDR/Options.ini", QSettings::IniFormat);
            nrPar.load(ns);
            setNrType(NrParams::loadMethod(ns));
        }
        pOpt->ui.sbNrDelay->setValue(settings.value("NR_Delay", 64).toInt());
        pOpt->ui.sbNrGain->setValue(settings.value("NR_Gain", 16).toInt());
        pOpt->ui.sbNrLeak->setValue(settings.value("NR_Leak", 10).toInt());
        pOpt->ui.sbAnfTaps->setValue(settings.value("ANF_Taps", 31).toInt());
        pOpt->ui.sbAnfDelay->setValue(settings.value("ANF_Delay", 64).toInt());
        pOpt->ui.sbAnfGain->setValue(settings.value("ANF_Gain", 10).toInt());
        pOpt->ui.sbAnfLeak->setValue(settings.value("ANF_Leak", 1).toInt());
        pOpt->ui.sbNb1Thr->setValue(settings.value("NB1_Thr", 20).toInt());
        pOpt->ui.sbNb2Thr->setValue(settings.value("NB2_Thr", 15).toInt());
        pOpt->ui.sbAlcAttak->setValue(settings.value("Alc_Attak", 2).toInt());
        pOpt->ui.sbAlcDecay->setValue(settings.value("Alc_Decay", 10).toInt());
        pOpt->ui.sbAlcHang->setValue(settings.value("Alc_Hang", 500).toInt());
        pOpt->ui.sbAgcSlope->setValue(settings.value("Agc_slope", 0).toInt());
        OnOptAgcSlope(pOpt->ui.sbAgcSlope->value());
        pOpt->ui.sbAgcGain->setValue(settings.value("Agc_Maxgain", 90).toInt());
        pOpt->ui.sbAgcAttak->setValue(settings.value("Agc_Attak", 2).toInt());
        OnOptAgcAttak(pOpt->ui.sbAgcAttak->value());
        pOpt->ui.sbAgcDecay->setValue(settings.value("Agc_Decay", 500).toInt());
        OnOptAgcDecay(pOpt->ui.sbAgcDecay->value());
        pOpt->ui.sbAgcHang->setValue(settings.value("Agc_Hang", 500).toInt());
        OnOptAgcHang(pOpt->ui.sbAgcHang->value());
        pOpt->ui.sbAgcHangThresh->setValue(settings.value("Agc_HangThresh", 0).toInt());
        OnOptAgcHangThr(pOpt->ui.sbAgcHangThresh->value());
        pOpt->ui.sbAgcFixGain->setValue(settings.value("Agc_FixGain", 70).toInt());
        pOpt->ui.cbWinType->setCurrentIndex(settings.value("Window_type", 11).toInt());
        pOpt->ui.chbPoliphase->setChecked(settings.value("Polyphase_FFT", false).toBool());
        OnSetPolyphase(pOpt->ui.chbPoliphase->checkState());
        pOpt->ui.sbTxOutFilterFreqSsb->setValue(settings.value("TxFilterHighFssb", 3000).toInt());
        pOpt->ui.sbTxInFilterFreqSsb->setValue(settings.value("TxFilterLowFssb", 100).toInt());
        pOpt->ui.sbTxOutFilterFreqDig->setValue(settings.value("TxFilterHighFdig", 3000).toInt());
        pOpt->ui.sbTxInFilterFreqDig->setValue(settings.value("TxFilterLowFdig", 100).toInt());
        pOpt->ui.sbTxOutFilterFreqAm->setValue(settings.value("TxFilterHighFam", 3000).toInt());
        pOpt->ui.sbTxOutFilterFreqFmn->setValue(settings.value("TxFilterHighFfmn", 3000).toInt());
        pOpt->ui.sbTxCarrier->setValue(settings.value("sbAmCarrier", 90).toInt());
        OnAmCarrier(pOpt->ui.sbTxCarrier->value());
        pOpt->ui.sbDigL->setValue(settings.value("sbDigL", 2200).toInt());
        pOpt->ui.sbDigU->setValue(settings.value("sbDigU", 1200).toInt());
        ui->sbSWSpeed->setValue(settings.value("sbCWSpeed", 25).toInt());
        ui->sbCwDelay->setValue(settings.value("sbDelayTxOut", 200).toInt());
        pOpt->ui.cbKeyPttLine->setCurrentIndex(settings.value("SecKeyPttLine", 0).toInt());
        pOpt->ui.cbKeyKeyLine->setCurrentIndex(settings.value("SecKeyKeyLine", 0).toInt());
        {
            // External Key: OFF or the COM port by its name (opened by the list, Options::keyOpen);
            // a port that is not there any more: OFF
            int i = pOpt->ui.cbKeyPortName->findText(settings.value("ExtKeyPort", "OFF").toString());
            pOpt->ui.cbKeyPortName->setCurrentIndex(i > 0 ? i : 0);
        }
        // the device keyer (protocol defaults where the protocol has them)
        pOpt->ui.cbKeyerMode->setCurrentIndex(qBound(0, settings.value("KeyerMode", 2).toInt(), 2));
        pOpt->ui.sbKeyerSpeed->setValue(settings.value("KeyerSpeed", 20).toInt());
        pOpt->ui.sbKeyerWeight->setValue(settings.value("KeyerWeight", 50).toInt());
        pOpt->ui.chbPaddleSwap->setChecked(settings.value("PaddleSwap", false).toBool());
        pOpt->ui.chbAutoSpace->setChecked(settings.value("KeyerAutoSpace", false).toBool());
        pOpt->ui.slSideToneLevel->setValue(qBound(0, settings.value("SideToneLevelPct", 50).toInt(), 99));
        pOpt->ui.sbSideToneFreq->setValue(settings.value("SideToneFreq", 700).toInt());
        pOpt->ui.sbHangTime->setValue(settings.value("HangTime", 250).toInt());
        pOpt->ui.chbCwDemo->setChecked(settings.value("CwDemo", false).toBool());
        ui->sbSWSpeed->setValue(pOpt->ui.sbKeyerSpeed->value());
        ui->sbCwDelay->setValue(pOpt->ui.sbHangTime->value());
        sendKeyer();
        pOpt->SetProg0(settings.value("cbProg0", false).toBool(), settings.value("Prog0", "").toString());
        pOpt->SetProg1(settings.value("cbProg1", false).toBool(), settings.value("Prog1", "").toString());
        pOpt->SetProg2(settings.value("cbProg2", false).toBool(), settings.value("Prog2", "").toString());
        pOpt->SetProg3(settings.value("cbProg3", false).toBool(), settings.value("Prog3", "").toString());
        pOpt->SetProg4(settings.value("cbProg4", false).toBool(), settings.value("Prog4", "").toString());
        ui->slSr->setValue(settings.value("SpRate", 10).toInt());
        ui->slWr->setValue(settings.value("WfRate", 30).toInt());
        pGraph->pGl->SetSpectrRate(ui->slSr->value());
        pGraph->pGl->SetWaterfallRate(ui->slWr->value());
        pOpt->ui.chbCatEnable->setChecked(settings.value("CatOn", false).toBool());
        pOpt->ui.cbCatPortName->setCurrentIndex(settings.value("CatPortName", 0).toInt());
        pOpt->ui.cbBaudRate->setCurrentIndex(settings.value("CatBoudrate", 0).toInt());
        pOpt->ui.cbCatStopBits->setCurrentIndex(settings.value("CatStopBits", 0).toInt());
        pOpt->ui.cbCatParity->setCurrentIndex(settings.value("CatParity", 0).toInt());
        pOpt->ui.cbCatData->setCurrentIndex(settings.value("CatData", 3).toInt());
        pOpt->ui.cbCatPttLine->setCurrentIndex(settings.value("CatPttLine", 0).toInt());
        pOpt->ui.cbCatKeyLine->setCurrentIndex(settings.value("CatKeyLine", 0).toInt());
        pCatManager->Open(pOpt->ui.chbCatEnable->isChecked());
        pTci->loadSettings();          // TCI server (Options -> Remote): its own group of Options.ini
        pFtPanel->loadSettings();      // FT window: its own group of Options.ini
        pGraph->setBottomHeight(pFtPanel->waterfallHeight());
        pJs8Panel->loadSettings();     // JS8 window: its own group
        {
            QSettings ws(QDir::homePath() + "/MicronSDR/Options.ini", QSettings::IniFormat);
            ftModeUi(ws.value("FT/LastWindow", 0).toInt() == 1 ? (int)FT_JS8 : pFtPanel->mode());
        }
        pOpt->ui.chbPttEnable->setChecked(settings.value("PttEnable", false).toBool());
        pOpt->ui.cbPttPortName->setCurrentIndex(settings.value("PttPortName", 0).toInt());
        pOpt->ui.chbPttDtr->setChecked(settings.value("PortDtr", false).toBool());
        pOpt->ui.chbPttRts->setChecked(settings.value("PortRts", false).toBool());
        pOpt->pttOpen(pOpt->ui.chbPttEnable->isChecked());
        pOpt->ui.sbColibrFreqNum->setValue(coeffToRef(CalibrateFreq));
        pOpt->ui.chbSwapLineIn->setChecked(settings.value("SwapLineIn", false).toBool());
        pOpt->ui.chbSwapLineOut->setChecked(settings.value("SwapLineOut", false).toBool());
        ChangeSwapLineIn((int)pOpt->ui.chbSwapLineIn->isChecked());
        ChangeSwapLineOut((int)pOpt->ui.chbSwapLineOut->isChecked());
        pOpt->ui.chbExtCtrl->setChecked(settings.value("chbExControl", false).toBool());
        pOpt->ui.chb160Rx1->setChecked(settings.value("chb160Rx1", false).toBool());
        pOpt->ui.chb160Rx2->setChecked(settings.value("chb160Rx2", false).toBool());
        pOpt->ui.chb160Rx3->setChecked(settings.value("chb160Rx3", false).toBool());
        pOpt->ui.chb160Rx4->setChecked(settings.value("chb160Rx4", false).toBool());
        pOpt->ui.chb160Rx5->setChecked(settings.value("chb160Rx5", false).toBool());
        pOpt->ui.chb160Rx6->setChecked(settings.value("chb160Rx6", false).toBool());
        pOpt->ui.chb80Rx1->setChecked(settings.value("chb80Rx1", false).toBool());
        pOpt->ui.chb80Rx2->setChecked(settings.value("chb80Rx2", false).toBool());
        pOpt->ui.chb80Rx3->setChecked(settings.value("chb80Rx3", false).toBool());
        pOpt->ui.chb80Rx4->setChecked(settings.value("chb80Rx4", false).toBool());
        pOpt->ui.chb80Rx5->setChecked(settings.value("chb80Rx5", false).toBool());
        pOpt->ui.chb80Rx6->setChecked(settings.value("chb80Rx6", false).toBool());
        pOpt->ui.chb60Rx1->setChecked(settings.value("chb60Rx1", false).toBool());
        pOpt->ui.chb60Rx2->setChecked(settings.value("chb60Rx2", false).toBool());
        pOpt->ui.chb60Rx3->setChecked(settings.value("chb60Rx3", false).toBool());
        pOpt->ui.chb60Rx4->setChecked(settings.value("chb60Rx4", false).toBool());
        pOpt->ui.chb60Rx5->setChecked(settings.value("chb60Rx5", false).toBool());
        pOpt->ui.chb60Rx6->setChecked(settings.value("chb60Rx6", false).toBool());
        pOpt->ui.chb40Rx1->setChecked(settings.value("chb40Rx1", false).toBool());
        pOpt->ui.chb40Rx2->setChecked(settings.value("chb40Rx2", false).toBool());
        pOpt->ui.chb40Rx3->setChecked(settings.value("chb40Rx3", false).toBool());
        pOpt->ui.chb40Rx4->setChecked(settings.value("chb40Rx4", false).toBool());
        pOpt->ui.chb40Rx5->setChecked(settings.value("chb40Rx5", false).toBool());
        pOpt->ui.chb40Rx6->setChecked(settings.value("chb40Rx6", false).toBool());
        pOpt->ui.chb30Rx1->setChecked(settings.value("chb30Rx1", false).toBool());
        pOpt->ui.chb30Rx2->setChecked(settings.value("chb30Rx2", false).toBool());
        pOpt->ui.chb30Rx3->setChecked(settings.value("chb30Rx3", false).toBool());
        pOpt->ui.chb30Rx4->setChecked(settings.value("chb30Rx4", false).toBool());
        pOpt->ui.chb30Rx5->setChecked(settings.value("chb30Rx5", false).toBool());
        pOpt->ui.chb30Rx6->setChecked(settings.value("chb30Rx6", false).toBool());
        pOpt->ui.chb20Rx1->setChecked(settings.value("chb20Rx1", false).toBool());
        pOpt->ui.chb20Rx2->setChecked(settings.value("chb20Rx2", false).toBool());
        pOpt->ui.chb20Rx3->setChecked(settings.value("chb20Rx3", false).toBool());
        pOpt->ui.chb20Rx4->setChecked(settings.value("chb20Rx4", false).toBool());
        pOpt->ui.chb20Rx5->setChecked(settings.value("chb20Rx5", false).toBool());
        pOpt->ui.chb20Rx6->setChecked(settings.value("chb20Rx6", false).toBool());
        pOpt->ui.chb17Rx1->setChecked(settings.value("chb17Rx1", false).toBool());
        pOpt->ui.chb17Rx2->setChecked(settings.value("chb17Rx2", false).toBool());
        pOpt->ui.chb17Rx3->setChecked(settings.value("chb17Rx3", false).toBool());
        pOpt->ui.chb17Rx4->setChecked(settings.value("chb17Rx4", false).toBool());
        pOpt->ui.chb17Rx5->setChecked(settings.value("chb17Rx5", false).toBool());
        pOpt->ui.chb17Rx6->setChecked(settings.value("chb17Rx6", false).toBool());
        pOpt->ui.chb15Rx1->setChecked(settings.value("chb15Rx1", false).toBool());
        pOpt->ui.chb15Rx2->setChecked(settings.value("chb15Rx2", false).toBool());
        pOpt->ui.chb15Rx3->setChecked(settings.value("chb15Rx3", false).toBool());
        pOpt->ui.chb15Rx4->setChecked(settings.value("chb15Rx4", false).toBool());
        pOpt->ui.chb15Rx5->setChecked(settings.value("chb15Rx5", false).toBool());
        pOpt->ui.chb15Rx6->setChecked(settings.value("chb15Rx6", false).toBool());
        pOpt->ui.chb12Rx1->setChecked(settings.value("chb12Rx1", false).toBool());
        pOpt->ui.chb12Rx2->setChecked(settings.value("chb12Rx2", false).toBool());
        pOpt->ui.chb12Rx3->setChecked(settings.value("chb12Rx3", false).toBool());
        pOpt->ui.chb12Rx4->setChecked(settings.value("chb12Rx4", false).toBool());
        pOpt->ui.chb12Rx5->setChecked(settings.value("chb12Rx5", false).toBool());
        pOpt->ui.chb12Rx6->setChecked(settings.value("chb12Rx6", false).toBool());
        pOpt->ui.chb10Rx1->setChecked(settings.value("chb10Rx1", false).toBool());
        pOpt->ui.chb10Rx2->setChecked(settings.value("chb10Rx2", false).toBool());
        pOpt->ui.chb10Rx3->setChecked(settings.value("chb10Rx3", false).toBool());
        pOpt->ui.chb10Rx4->setChecked(settings.value("chb10Rx4", false).toBool());
        pOpt->ui.chb10Rx5->setChecked(settings.value("chb10Rx5", false).toBool());
        pOpt->ui.chb10Rx6->setChecked(settings.value("chb10Rx6", false).toBool());
        pOpt->ui.chb6Rx1->setChecked(settings.value("chb6Rx1", false).toBool());
        pOpt->ui.chb6Rx2->setChecked(settings.value("chb6Rx2", false).toBool());
        pOpt->ui.chb6Rx3->setChecked(settings.value("chb6Rx3", false).toBool());
        pOpt->ui.chb6Rx4->setChecked(settings.value("chb6Rx4", false).toBool());
        pOpt->ui.chb6Rx5->setChecked(settings.value("chb6Rx5", false).toBool());
        pOpt->ui.chb6Rx6->setChecked(settings.value("chb6Rx6", false).toBool());
        pOpt->ui.chb2Rx1->setChecked(settings.value("chb2Rx1", false).toBool());
        pOpt->ui.chb2Rx2->setChecked(settings.value("chb2Rx2", false).toBool());
        pOpt->ui.chb2Rx3->setChecked(settings.value("chb2Rx3", false).toBool());
        pOpt->ui.chb2Rx4->setChecked(settings.value("chb2Rx4", false).toBool());
        pOpt->ui.chb2Rx5->setChecked(settings.value("chb2Rx5", false).toBool());
        pOpt->ui.chb2Rx6->setChecked(settings.value("chb2Rx6", false).toBool());
        pOpt->ui.chb07Rx1->setChecked(settings.value("chb07Rx1", false).toBool());
        pOpt->ui.chb07Rx2->setChecked(settings.value("chb07Rx2", false).toBool());
        pOpt->ui.chb07Rx3->setChecked(settings.value("chb07Rx3", false).toBool());
        pOpt->ui.chb07Rx4->setChecked(settings.value("chb07Rx4", false).toBool());
        pOpt->ui.chb07Rx5->setChecked(settings.value("chb07Rx5", false).toBool());
        pOpt->ui.chb07Rx6->setChecked(settings.value("chb07Rx6", false).toBool());
        pOpt->ui.chb160Tx1->setChecked(settings.value("chb160Tx1", false).toBool());
        pOpt->ui.chb160Tx2->setChecked(settings.value("chb160Tx2", false).toBool());
        pOpt->ui.chb160Tx3->setChecked(settings.value("chb160Tx3", false).toBool());
        pOpt->ui.chb160Tx4->setChecked(settings.value("chb160Tx4", false).toBool());
        pOpt->ui.chb160Tx5->setChecked(settings.value("chb160Tx5", false).toBool());
        pOpt->ui.chb160Tx6->setChecked(settings.value("chb160Tx6", false).toBool());
        pOpt->ui.chb80Tx1->setChecked(settings.value("chb80Tx1", false).toBool());
        pOpt->ui.chb80Tx2->setChecked(settings.value("chb80Tx2", false).toBool());
        pOpt->ui.chb80Tx3->setChecked(settings.value("chb80Tx3", false).toBool());
        pOpt->ui.chb80Tx4->setChecked(settings.value("chb80Tx4", false).toBool());
        pOpt->ui.chb80Tx5->setChecked(settings.value("chb80Tx5", false).toBool());
        pOpt->ui.chb80Tx6->setChecked(settings.value("chb80Tx6", false).toBool());
        pOpt->ui.chb60Tx1->setChecked(settings.value("chb60Tx1", false).toBool());
        pOpt->ui.chb60Tx2->setChecked(settings.value("chb60Tx2", false).toBool());
        pOpt->ui.chb60Tx3->setChecked(settings.value("chb60Tx3", false).toBool());
        pOpt->ui.chb60Tx4->setChecked(settings.value("chb60Tx4", false).toBool());
        pOpt->ui.chb60Tx5->setChecked(settings.value("chb60Tx5", false).toBool());
        pOpt->ui.chb60Tx6->setChecked(settings.value("chb60Tx6", false).toBool());
        pOpt->ui.chb40Tx1->setChecked(settings.value("chb40Tx1", false).toBool());
        pOpt->ui.chb40Tx2->setChecked(settings.value("chb40Tx2", false).toBool());
        pOpt->ui.chb40Tx3->setChecked(settings.value("chb40Tx3", false).toBool());
        pOpt->ui.chb40Tx4->setChecked(settings.value("chb40Tx4", false).toBool());
        pOpt->ui.chb40Tx5->setChecked(settings.value("chb40Tx5", false).toBool());
        pOpt->ui.chb40Tx6->setChecked(settings.value("chb40Tx6", false).toBool());
        pOpt->ui.chb30Tx1->setChecked(settings.value("chb30Tx1", false).toBool());
        pOpt->ui.chb30Tx2->setChecked(settings.value("chb30Tx2", false).toBool());
        pOpt->ui.chb30Tx3->setChecked(settings.value("chb30Tx3", false).toBool());
        pOpt->ui.chb30Tx4->setChecked(settings.value("chb30Tx4", false).toBool());
        pOpt->ui.chb30Tx5->setChecked(settings.value("chb30Tx5", false).toBool());
        pOpt->ui.chb30Tx6->setChecked(settings.value("chb30Tx6", false).toBool());
        pOpt->ui.chb20Tx1->setChecked(settings.value("chb20Tx1", false).toBool());
        pOpt->ui.chb20Tx2->setChecked(settings.value("chb20Tx2", false).toBool());
        pOpt->ui.chb20Tx3->setChecked(settings.value("chb20Tx3", false).toBool());
        pOpt->ui.chb20Tx4->setChecked(settings.value("chb20Tx4", false).toBool());
        pOpt->ui.chb20Tx5->setChecked(settings.value("chb20Tx5", false).toBool());
        pOpt->ui.chb20Tx6->setChecked(settings.value("chb20Tx6", false).toBool());
        pOpt->ui.chb17Tx1->setChecked(settings.value("chb17Tx1", false).toBool());
        pOpt->ui.chb17Tx2->setChecked(settings.value("chb17Tx2", false).toBool());
        pOpt->ui.chb17Tx3->setChecked(settings.value("chb17Tx3", false).toBool());
        pOpt->ui.chb17Tx4->setChecked(settings.value("chb17Tx4", false).toBool());
        pOpt->ui.chb17Tx5->setChecked(settings.value("chb17Tx5", false).toBool());
        pOpt->ui.chb17Tx6->setChecked(settings.value("chb17Tx6", false).toBool());
        pOpt->ui.chb15Tx1->setChecked(settings.value("chb15Tx1", false).toBool());
        pOpt->ui.chb15Tx2->setChecked(settings.value("chb15Tx2", false).toBool());
        pOpt->ui.chb15Tx3->setChecked(settings.value("chb15Tx3", false).toBool());
        pOpt->ui.chb15Tx4->setChecked(settings.value("chb15Tx4", false).toBool());
        pOpt->ui.chb15Tx5->setChecked(settings.value("chb15Tx5", false).toBool());
        pOpt->ui.chb15Tx6->setChecked(settings.value("chb15Tx6", false).toBool());
        pOpt->ui.chb12Tx1->setChecked(settings.value("chb12Tx1", false).toBool());
        pOpt->ui.chb12Tx2->setChecked(settings.value("chb12Tx2", false).toBool());
        pOpt->ui.chb12Tx3->setChecked(settings.value("chb12Tx3", false).toBool());
        pOpt->ui.chb12Tx4->setChecked(settings.value("chb12Tx4", false).toBool());
        pOpt->ui.chb12Tx5->setChecked(settings.value("chb12Tx5", false).toBool());
        pOpt->ui.chb12Tx6->setChecked(settings.value("chb12Tx6", false).toBool());
        pOpt->ui.chb10Tx1->setChecked(settings.value("chb10Tx1", false).toBool());
        pOpt->ui.chb10Tx2->setChecked(settings.value("chb10Tx2", false).toBool());
        pOpt->ui.chb10Tx3->setChecked(settings.value("chb10Tx3", false).toBool());
        pOpt->ui.chb10Tx4->setChecked(settings.value("chb10Tx4", false).toBool());
        pOpt->ui.chb10Tx5->setChecked(settings.value("chb10Tx5", false).toBool());
        pOpt->ui.chb10Tx6->setChecked(settings.value("chb10Tx6", false).toBool());
        pOpt->ui.chb6Tx1->setChecked(settings.value("chb6Tx1", false).toBool());
        pOpt->ui.chb6Tx2->setChecked(settings.value("chb6Tx2", false).toBool());
        pOpt->ui.chb6Tx3->setChecked(settings.value("chb6Tx3", false).toBool());
        pOpt->ui.chb6Tx4->setChecked(settings.value("chb6Tx4", false).toBool());
        pOpt->ui.chb6Tx5->setChecked(settings.value("chb6Tx5", false).toBool());
        pOpt->ui.chb6Tx6->setChecked(settings.value("chb6Tx6", false).toBool());
        pOpt->ui.chb2Tx1->setChecked(settings.value("chb2Tx1", false).toBool());
        pOpt->ui.chb2Tx2->setChecked(settings.value("chb2Tx2", false).toBool());
        pOpt->ui.chb2Tx3->setChecked(settings.value("chb2Tx3", false).toBool());
        pOpt->ui.chb2Tx4->setChecked(settings.value("chb2Tx4", false).toBool());
        pOpt->ui.chb2Tx5->setChecked(settings.value("chb2Tx5", false).toBool());
        pOpt->ui.chb2Tx6->setChecked(settings.value("chb2Tx6", false).toBool());
        pOpt->ui.chb07Tx1->setChecked(settings.value("chb07Tx1", false).toBool());
        pOpt->ui.chb07Tx2->setChecked(settings.value("chb07Tx2", false).toBool());
        pOpt->ui.chb07Tx3->setChecked(settings.value("chb07Tx3", false).toBool());
        pOpt->ui.chb07Tx4->setChecked(settings.value("chb07Tx4", false).toBool());
        pOpt->ui.chb07Tx5->setChecked(settings.value("chb07Tx5", false).toBool());
        pOpt->ui.chb07Tx6->setChecked(settings.value("chb07Tx6", false).toBool());

        pGraph->pGl->pPanOpt->readSettings(&settings);
#ifdef Q_OS_WIN
        pPanel->readSettings(&settings);
#endif
        pSmeter->restoreSettings(&settings);
        pMem->readSettings(&settings);
        pathTmp = settings.value("CalibrationPath", QDir::homePath()).toString();
        pOpt->setWaveFilesDirLocation(settings.value("waveFileDefaultPath", "").toString());
        pGraph->pGl->readSettings(&settings);
        ui->pb3D->setChecked(pGraph->pGl->is3D());
        isGenTx = settings.value("GenTx", false).toBool();
        pGraph->pGl->setTxAnywhere(txAnywhere());

        // TX delay of the device (UCP 58, protocol default 25 ms) and the SPK button (UCP 43)
        pOpt->ui.sbPaTxDelayValue->setValue(qBound(8, settings.value("TxDelay", 25).toInt(), 255));
        pSdrCtrl->setTxDelay(pOpt->ui.sbPaTxDelayValue->value());
        ui->pbSpk->setChecked(settings.value("Speaker", false).toBool());
        pSdrCtrl->setSpeaker(ui->pbSpk->isChecked());
        tmpIValue = settings.value("VolumeVoiceTxValue", 0).toInt();
        if(tmpIValue < pOpt->ui.sbVoiceVolumeTx->minimum() || tmpIValue > pOpt->ui.sbVoiceVolumeTx->maximum())
        {
            qWarning() << "MicronSDR: readSettings(): VolumeVoiceTxValue = " << tmpIValue;
            tmpIValue = 0;
        }
        pOpt->ui.sbVoiceVolumeTx->setValue(tmpIValue);
    settings.endGroup();

    pGraph->pGl->SetSampleRate(SdrPlugin::panoramaSpanHz());     // band scope (BS0) width, not the DSP rate
    qDebug() << "MicronSDR: readSettings: band" << CurrentBandIndex << "mode" << OptBands[CurrentBandIndex].CurrentModeIndex
             << "filter" << OptBands[CurrentBandIndex].Mode[OptBands[CurrentBandIndex].CurrentModeIndex].FilterIndex;
    pBandBut->button(CurrentBandIndex)->setChecked(true);
    bandLiveBusy = false;
    selectBand(CurrentBandIndex, BAND_LIVE);
    pGraph->pGl->SetFilter2(-pGraph->pGl->GetDDSFreq() + pVfoB->value());
}

void MicronSDR::defaultSettings()
{
    // MicronSDR: the default settings are Config_1.cfg next to the program (all the settings: options,
    // calibration, Drive / Tone, PureSignal). Without that file - the built-in defaults of the program.
    const QString def = ConfigFile::defaultPath();
    if(QFile::exists(def))
    {
        loadConfigAndRestart(def, tr("All the current settings will be replaced by the default settings\n%1\n\n"
                                     "The program will restart. Continue?").arg(def));
        return;
    }
    if(QMessageBox::question(this, tr("Default settings"),
                             tr("There is no %1.\nSet the built-in defaults of the program for the options?\n\n"
                                "The program will restart.").arg(def),
                             QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
        return;
    if(ui->pbStart->isChecked())
        OnStart(false);
    if(!ConfigFile::requestBuiltinDefaults())
    {
        QMessageBox::warning(this, tr("Default settings"), tr("Can't write %1").arg(ConfigFile::pendingPath()));
        return;
    }
    skipSaveOnExit = true;
    restartProgram();
}

// MicronSDR: the program again (Options -> Load / Default), the new copy waits until this one is closed
void MicronSDR::restartProgram()
{
    qDebug() << "MicronSDR: restart";
    if(!QProcess::startDetached(QCoreApplication::applicationFilePath(), QStringList() << "--wait" << "3000",
                                QCoreApplication::applicationDirPath()))
    {
        QMessageBox::information(this, tr("Restart"), tr("Can't restart the program. The settings are set at the next start."));
        qWarning() << "MicronSDR: restartProgram(): can't start" << QCoreApplication::applicationFilePath();
    }
    close();
}

// MicronSDR: the settings of a file are put in place at the restart, before anything reads them (main.cpp)
void MicronSDR::loadConfigAndRestart(const QString &fileName, const QString &question)
{
    QString why;
    if(!ConfigFile::check(fileName, &why))
    {
        QMessageBox::warning(this, tr("Load settings"), tr("Can't load %1:\n%2").arg(fileName, why));
        qWarning().noquote() << "MicronSDR: loadConfig():" << why;
        return;
    }
    if(QMessageBox::question(this, tr("Load settings"), question,
                             QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
        return;
    const QString pending = ConfigFile::pendingPath();
    QFile::remove(pending);
    if(!QFile::copy(fileName, pending))
    {
        QMessageBox::warning(this, tr("Load settings"), tr("Can't copy %1 to %2").arg(fileName, pending));
        qWarning().noquote() << "MicronSDR: loadConfig(): can't copy" << fileName << "to" << pending;
        return;
    }
    {
        // a device configuration: its device whatever the file says
        const QString base = QFileInfo(fileName).fileName();
        if(base.compare("Micron_RX.cfg", Qt::CaseInsensitive) == 0 || base.compare("Micron_TRX.cfg", Qt::CaseInsensitive) == 0)
        {
            QSettings c(pending, QSettings::IniFormat);
            c.setValue("Options/OptionsWindow/SDRPluginIndex", base.startsWith("Micron_RX", Qt::CaseInsensitive) ? 1 : 0);
            c.sync();
        }
    }
    qDebug().noquote() << "MicronSDR: loadConfig(): loading" << fileName << "at the restart";
    if(ui->pbStart->isChecked())
        OnStart(false);
    skipSaveOnExit = true;      // the current settings are not saved over the loaded ones
    restartProgram();
}

void MicronSDR::defaultCalibrations()
{
     QMessageBox msgBox(pMem);
     msgBox.setText("The options is set to default.                      ");
     msgBox.setInformativeText("Do you want to set calibrations to default?");
     msgBox.setStandardButtons(QMessageBox::Ok | QMessageBox::Cancel);
     msgBox.setDefaultButton(QMessageBox::Cancel);
     msgBox.setIcon(QMessageBox::Information);
     msgBox.resize(300, 100);
     int ret = msgBox.exec();
     if(ret == QMessageBox::Ok)
     {
         if(ui->pbStart->isChecked())
             OnStart(false);
         writeSettings();
         if(!QFile::remove(QDir::homePath()+"/MicronSDR/SunSDR.ini"))
         {
             QMessageBox::warning(pMem, tr("MicronSDR warning"), tr("Can't remove calibration file SunSDR.ini.\n"), QMessageBox::Ok);
             qWarning() << "MicronSDR: defaultCalibrations(): Can't remove calibration file SunSDR.ini!";
             return;
         }
         readSettings();
     }
}

void MicronSDR::onOptionsApply()
{
    writeSettings();
}

void MicronSDR::OnLoad()
{
    // MicronSDR: all the settings from a file (.cfg, an old Options.ini too)
    writeSettings();
    QString fileName = QFileDialog::getOpenFileName(this, tr("Load settings"), QCoreApplication::applicationDirPath(),
                                                    tr("MicronSDR settings (*.cfg);;Old ExpertSDR options (*.ini);;All files (*)"));
    if(fileName.isEmpty())
        return;
    loadConfigAndRestart(fileName, tr("All the current settings will be replaced by the settings of\n%1\n\n"
                                      "The program will restart. Continue?").arg(fileName));
}

void MicronSDR::OnSaveAs()
{
    // MicronSDR: all the current settings (options, calibration, Drive / Tone, PureSignal corrections) into
    // one file; a new name is offered (Config_2.cfg, Config_3.cfg ...), Config_1.cfg holds the default settings
    writeSettings();
    const QString dir = QCoreApplication::applicationDirPath();
    int n = 2;
    while(QFile::exists(QString("%1/Config_%2.cfg").arg(dir).arg(n)))
        n++;
    QString fileName = QFileDialog::getSaveFileName(this, tr("Save settings"), QString("%1/Config_%2.cfg").arg(dir).arg(n),
                                                    tr("MicronSDR settings (*.cfg)"));
    if(fileName.isEmpty())
        return;
    if(QFileInfo(fileName).suffix().isEmpty())
        fileName += ".cfg";
    QString why;
    if(!ConfigFile::exportTo(fileName, &why))
        QMessageBox::warning(this, tr("Save settings"), why);
    else if(QFileInfo(fileName) == QFileInfo(ConfigFile::defaultPath()))
        qDebug() << "MicronSDR: OnSaveAs(): the default settings (Config_1.cfg) are replaced by the current ones";
}

void MicronSDR::OnLoadCalibration()
{
    writeSettings();
    QString fileName = QFileDialog::getOpenFileName(this, tr("Open calibration file"), pathTmp+"/SunSDR.ini", tr("SunSDR calibrations file (*.ini)"));
    QFileInfo fInfo(fileName);
    if(!fInfo.isFile())
    {
        qWarning() << "MicronSDR: OnLoadCalibration(): File SunSDR.ini not found!";
        return;
    }
    QByteArray br;
    QFile file(fileName);
    file.open(QFile::ReadOnly);
    br = file.readLine(9);
    file.close();
    QString str(br);
    if(str != "[SunSDR]")
    {
        QMessageBox msgBox;
        msgBox.setIcon(QMessageBox::Warning);
        msgBox.setText("This file is not MicronSDR calibration file!");
        msgBox.exec();
        qWarning() << "MicronSDR: OnLoadCalibration(): Loaded file is not MicronSDR calibration file!";
        return;
    }
    if(!QFile::remove(QDir::homePath()+"/MicronSDR/SunSDR.ini"))
        qWarning() << "MicronSDR: OnLoadCalibration(): Can't remove old calibration file!";
    if(!QFile::copy(fileName, QDir::homePath()+"/MicronSDR/SunSDR.ini"))
        qWarning() << "MicronSDR: OnLoadCalibration(): Can't copy calibration file!";
    readSettings();
}

void MicronSDR::OnSaveAsCalibration()
{
    writeSettings();
    QString fileName = QFileDialog::getSaveFileName(this, tr("Save calibration file"), pathTmp+"/SunSDR.ini", tr("SunSDR calibrations file (*.ini)"));
    if(fileName.isEmpty())
    {
        qWarning() << "MicronSDR: OnSaveAsCalibration(): Destination file not found!";
        return;
    }
    if(!QFile::copy(QDir::homePath()+"/MicronSDR/SunSDR.ini", fileName))
        qWarning() << "MicronSDR: OnSaveAsCalibration(): Can't copy calibration file!";
}

// Start Calibration: the receiver goes to the Test Frequency (coefficient 1, AM), the IQ is
// captured quickly, the carrier searched within +-1 kHz; then the old state comes back with the
// new coefficient. No dialogs before; errors (not started, transmitting, no / weak signal) and the
// result are shown.
void MicronSDR::OnStartCalibration()
{
    if(calBusy)
        return;
    if(!ui->pbStart->isChecked())
    {
        QMessageBox::warning(pOpt, tr("Frequency Calibration"), tr("The program is not started.\nPress Start and try again."));
        return;
    }
    if(TrxMode == TX)
    {
        QMessageBox::warning(pOpt, tr("Frequency Calibration"), tr("Not possible during the transmission."));
        return;
    }
    calBusy = true;
    pOpt->ui.pbStartCalibProc->setEnabled(false);
    pOpt->ui.pbResetCalib->setEnabled(false);
    pOpt->ui.pbStartCalibProc->setText(tr("Calibrating..."));
    calTestHz = pOpt->ui.sbTestFreq->value();
    calOldCoeff = pOpt->ui.sbColibrFreqNum->value();
    calPass = 1;
    if(rxFocus == 1)
        setRxFocus(0);
    pushState();
    pOpt->ui.sbColibrFreqNum->setValue(0.0);    // measured with the uncorrected clock
    pModeBut->button(AM)->setChecked(true);
    OnChangeMode(AM);                           // no CW tone offset: RX0 centre = receiver
    OnChangeStationFreq(calTestHz);
    // the device retunes, the old samples leave the rings: then the capture
    QTimer::singleShot(600, this, [this]() { calCapture(); });
}

void MicronSDR::calStore(const float *left, const float *right, unsigned long n)
{
    int w = calWr;
    for(unsigned long i = 0; i < n && w < CAL_N; i++, w++)
    {
        calRe[w] = right[i];
        calIm[w] = left[i];
    }
    calWr = w;
    if(w >= CAL_N)
        calCapturing = false;
}

void MicronSDR::calCapture()
{
    if(calRe.size() != (size_t)CAL_N)
    {
        calRe.assign(CAL_N, 0.0f);
        calIm.assign(CAL_N, 0.0f);
    }
    calWr = 0;
    calTimer.start();
    calCapturing = true;
    // wait for the capture (0.68 s of samples), then the analysis at leisure
    QTimer *t = new QTimer(this);
    connect(t, &QTimer::timeout, this, [this, t]() {
        if(!calCapturing && calWr >= CAL_N)
        {
            t->stop();
            t->deleteLater();
            calAnalyse();
        }
        else if(calTimer.elapsed() > 3000 || !ui->pbStart->isChecked())
        {
            t->stop();
            t->deleteLater();
            calCapturing = false;
            calFinish(false, tr("No samples from the receiver (is the device running?)."));
        }
    });
    t->start(50);
}

void MicronSDR::calAnalyse()
{
    const int N = CAL_N;
    const double fs = pOpt->getSampleRate() > 0 ? (double)pOpt->getSampleRate() : 48000.0;
    const double df = fs/N;
    std::vector<float> re(N), im(N);
    double winSum = 0.0;
    for(int i = 0; i < N; i++)
    {
        double x = 2.0*M_PI*i/(N - 1);
        float w = (float)(0.35875 - 0.48829*cos(x) + 0.14128*cos(2*x) - 0.01168*cos(3*x));
        winSum += w;
        re[i] = calRe[i]*w;
        im[i] = calIm[i]*w;
    }
    fftRadix2(re.data(), im.data(), N);
    // bins within +-1 kHz around the test frequency (bin 0 = the receiver frequency)
    const int K = (int)(1000.0/df);
    auto pw = [&](int k) { int b = k & (N - 1); return re[b]*(double)re[b] + im[b]*(double)im[b]; };
    int kMax = 0;
    double pMax = -1.0;
    std::vector<double> all;
    all.reserve(2*K + 1);
    for(int k = -K; k <= K; k++)
    {
        double p = pw(k);
        all.push_back(p);
        if(p > pMax)
        {
            pMax = p;
            kMax = k;
        }
    }
    // noise: the median of the band (the carrier takes a few bins only)
    std::vector<double> srt = all;
    std::nth_element(srt.begin(), srt.begin() + srt.size()/2, srt.end());
    double noise = srt[srt.size()/2] + 1e-30;
    const double norm = 1.0/(winSum*winSum);    // full-scale tone = 0 dB in its bin
    double levelDb = 10.0*log10(pMax*norm + 1e-30);
    double snrDb = 10.0*log10(pMax/noise);
    if(snrDb < 20.0 || kMax == -K || kMax == K)
    {
        calFinish(false, tr("The test signal is not found or too weak within +-1 kHz of %1 Hz.\n"
                            "Peak level %2 dBFS, %3 dB above the noise (at least 20 dB needed).")
                  .arg(QLocale(QLocale::Russian).toString(calTestHz))
                  .arg(levelDb, 0, 'f', 1).arg(snrDb, 0, 'f', 1));
        return;
    }
    // interpolated peak: parabola through the log magnitudes of the three bins
    double a = 10.0*log10(pw(kMax - 1) + 1e-30), b = 10.0*log10(pw(kMax) + 1e-30), c = 10.0*log10(pw(kMax + 1) + 1e-30);
    double den = a - 2.0*b + c;
    double frac = (fabs(den) > 1e-12) ? 0.5*(a - c)/den : 0.0;
    frac = qBound(-0.5, frac, 0.5);
    double offsetHz = (kMax + frac)*df;         // the carrier is offsetHz above the receiver
    // the device tunes f*(1+e): the carrier at the test frequency appears at -f*e; the
    // coefficient c = 1/(1+e) makes the device tune right
    if(calPass == 1)
    {
        double coeff = (double)calTestHz/((double)calTestHz - offsetHz);
        calOffset1 = offsetHz;
        calLevel1 = levelDb;
        calSnr1 = snrDb;
        // pass 2 - the check: the new coefficient applied (the receiver retuned with it), the
        // carrier must now be at the test frequency; a wrong direction would double the offset
        pOpt->ui.sbColibrFreqNum->setValue(coeffToRef(coeff));  // applied (ChangedCalibrateNum retunes)
        calPass = 2;
        QTimer::singleShot(600, this, [this]() { calCapture(); });
        return;
    }
    // pass 2: the residual offset with the new coefficient
    const double tol = qMax(0.5, 0.2*fabs(calOffset1));
    const double coeff = CalibrateFreq;
    QString res = tr("Test frequency %1 Hz, level %2 dBFS, %3 dB above the noise.\n"
                     "Offset before: %4 Hz (%5 ppm)\nOffset after:  %6 Hz (check)\n"
                     "The 76.8 MHz reference: %7 Hz")
              .arg(QLocale(QLocale::Russian).toString(calTestHz))
              .arg(calLevel1, 0, 'f', 1).arg(calSnr1, 0, 'f', 1)
              .arg(calOffset1, 0, 'f', 2).arg(calOffset1/calTestHz*1e6, 0, 'f', 3)
              .arg(offsetHz, 0, 'f', 2)
              .arg(coeffToRef(coeff), 0, 'f', 1);
    if(fabs(offsetHz) > tol)
    {
        calFinish(false, tr("The check after the correction failed - the old coefficient is kept.\n") + res);
        return;
    }
    calFinish(true, res);
}

void MicronSDR::calFinish(bool ok, const QString &msg)
{
    if(!ok)
        pOpt->ui.sbColibrFreqNum->setValue(calOldCoeff);   // the old coefficient back
    popState();                                 // the old frequency, mode, filter, ATT
    calBusy = false;
    pOpt->ui.pbStartCalibProc->setText(tr("Start Calibration"));
    pOpt->ui.pbStartCalibProc->setEnabled(true);
    pOpt->ui.pbResetCalib->setEnabled(true);
    if(ok)
        QMessageBox::information(pOpt, tr("Frequency Calibration"), msg);
    else
        QMessageBox::warning(pOpt, tr("Frequency Calibration"), msg);
}

void MicronSDR::OnShowFullScreen(bool Full)
{
    // v342: back to the view it had - maximized, or its size and place
    if(Full)
    {
        if(isFullScreen())
            return;
        setProperty("fsWasMax", isMaximized());
        MainWindowSize = (isMaximized() ? normalGeometry().size() : size());
        MainWindowPos = (isMaximized() ? normalGeometry().topLeft() : pos());
        setProperty("fsActive", true);      // v343: no non-client area from now (nativeEvent)
        this->showFullScreen();
    }
    else
    {
        if(!isFullScreen())
            return;
        setProperty("fsActive", false);
        if(property("fsWasMax").toBool())
            this->showMaximized();
        else
        {
            this->showNormal();
            resize(MainWindowSize);
            move(MainWindowPos);
        }
        applyWindowsCaption();              // v343: the caption styles of the normal window back
    }
    updateMaxButton();
}

void MicronSDR::OnClose()
{
    close();
}

void MicronSDR::OnLpanel(bool Status)
{
    if(Status)
    {
        ui->WdgLpanel->setFixedHeight(55);
        ui->WdgMainGraph->resize(ui->WdgMainGraph->width(), height()-172);
        ui->WdgMainGraph->update();
    }
    else
    {
        ui->WdgLpanel->setFixedHeight(0);
        ui->WdgMainGraph->resize(ui->WdgMainGraph->width(), height()-120);
        ui->WdgMainGraph->update();
    }
    Splitter->resize(ui->WdgMainGraph->size());
    ui->verticalLayout->update();
    ui->horizontalLayout_7->update();
}

// The right side panel (memory of stations), button << / >>. Closed: the panel is HIDDEN, not
// squeezed to 0 px - QSplitter hides the handle of a hidden widget itself (a 0 px widget kept
// its handle: a strip at the right edge with the resize cursor, in the way of the window edge;
// hiding the handle by hand did not last, the splitter shows it again on its next layout).
void MicronSDR::OnMemPanel(bool Status)
{
    if(Splitter->count() < 2)
        return;
    QWidget *panel = Splitter->widget(1);
    // v338 / v339: the panel slides open and closed (220 ms, the panorama giving way). A slide
    // still running is stopped where it is (not finished: the panel stays), the new one starts
    // from there; its minimum width (250) is lifted while it slides - to 1 px: with 0 the splitter
    // falls back to the panel's minimum size hint (its column and table, ~170 px) and the slide
    // jumped between that and 0 (v347)
    bool sliding = false;
    if(QVariantAnimation *run = Splitter->findChild<QVariantAnimation *>("memPanelSlide"))
    {
        run->stop();                    // deleted when stopped
        sliding = true;
    }
    auto slide = [this, panel](int from, int to, std::function<void()> done) {
        const QList<int> sz = Splitter->sizes();
        const int total = sz.value(0) + sz.value(1);
        panel->setMinimumWidth(1);        // v347: 1, not 0 - at 0 QSplitter keeps the layout's minimum (a jump)
        QVariantAnimation *a = new QVariantAnimation(Splitter);
        a->setObjectName("memPanelSlide");
        a->setDuration(220);
        a->setEasingCurve(QEasingCurve::OutCubic);
        a->setStartValue(from);
        a->setEndValue(to);
        connect(a, &QVariantAnimation::valueChanged, Splitter, [this, total](const QVariant &v) {
            Splitter->setSizes(QList<int>() << total - v.toInt() << v.toInt());
        });
        connect(a, &QVariantAnimation::finished, Splitter, done);
        a->start(QAbstractAnimation::DeleteWhenStopped);
    };
    const bool animate = isVisible();   // not at the start of the program
    if(!Status)
    {
        ui->pbMemPan->setText(">>");
        if(!panel->isVisible())
        {
            panel->setMinimumWidth(250);
            return;
        }
        if(!sliding)
            splitOpt = Splitter->saveState();   // its width open (not a half-open one)
        const int w = Splitter->sizes().value(1);
        if(!animate || w <= 0)
        {
            panel->hide();
            panel->setMinimumWidth(250);
            return;
        }
        slide(w, 0, [panel]() {
            panel->hide();              // hidden at the end: QSplitter hides its handle too
            panel->setMinimumWidth(250);
        });
    }
    else
    {
        ui->pbMemPan->setText("<<");
        const bool wasVisible = panel->isVisible();
        const int fromW = wasVisible ? Splitter->sizes().value(1) : 0;  // reopened while closing: from there
        panel->setMinimumWidth(MEM_PANEL_MIN);
        panel->setMaximumWidth(MEM_PANEL_MAX);  // v396: was 1024 (a small range of widths)
        panel->show();
        if(!splitOpt.isEmpty())
            Splitter->restoreState(splitOpt);
        Splitter->setHandleWidth(1);    // v377: restoreState brings back the saved handle width (4 px)
        // a state saved while the panel was closed or squeezed: a usable width
        QList<int> sz = Splitter->sizes();
        if(sz.size() >= 2 && sz.at(1) < 250)
        {
            const int total = sz.at(0) + sz.at(1);
            sz = QList<int>() << qMax(0, total - 300) << 300;
            Splitter->setSizes(sz);
        }
        if(animate && (!wasVisible || sliding) && sz.size() >= 2 && sz.at(1) > fromW)
        {
            const int total = sz.at(0) + sz.at(1);
            panel->setMinimumWidth(1);        // v347: 1, not 0 - at 0 QSplitter keeps the layout's minimum (a jump)
            Splitter->setSizes(QList<int>() << total - fromW << fromW);
            slide(fromW, sz.at(1), [panel]() { panel->setMinimumWidth(250); });
        }
    }
}

void MicronSDR::OnOptions()
{
    qInfo("MicronSDR: Options shown (visible %d)", pOpt->isVisible() ? 1 : 0);   // v324: the log of a slow machine
    Frameless::probe(pOpt);                     // v325: painted or not (an empty window on a tablet)
    pOpt->show();
    pOpt->activateWindow();
}

void MicronSDR::OnAbout()
{
    pAbout->show();
    pAbout->activateWindow();
}

void MicronSDR::OnTimeClick()
{
    IsUtcTime = not IsUtcTime;
}

void MicronSDR::OnVacRxGain(int Val)
{
    pVac->setInGain(Val);
}

void MicronSDR::OnVacTxGain(int Val)
{
    pVac->setOutGain(Val);
}

void MicronSDR::OnPbVacEn(bool Stat)
{
    pOpt->ui.chbVacEnable->setChecked(Stat);
    int Mode = pModeBut->checkedId();
    if((Mode == CWL) || (Mode == CWU) || (Mode == DIGL) || (Mode == DIGU) || (Mode == FDV) || pOpt->ui.chbVacEnable->isChecked())
    {
        pVoiceRec->Stop();
        ui->pbVoicePlay->setEnabled(false);
        ui->pbVoiceRec->setEnabled(false);
    }
    else
    {
        ui->pbVoicePlay->setEnabled(true);
        ui->pbVoiceRec->setEnabled(true);
    }
}

void MicronSDR::onChangeDigLSb(int val)
{
    if(OptBands[CurrentBandIndex].CurrentModeIndex == DIGL)
        OnPitch(pOpt->ui.sbDigL->value());
}

void MicronSDR::onChangeDigUSb(int val)
{
    if(OptBands[CurrentBandIndex].CurrentModeIndex == DIGU)
        OnPitch(pOpt->ui.sbDigU->value());
}

void MicronSDR::OnPaOn(bool Status)
{
    paOn = Status;                  // PA button removed (Micron: no external PA control)
    // ExControl(CurrentBandIndex, (TRXMODE)ui->pbMox->isChecked());   // no external control on Micron
}

void MicronSDR::OnPreampChanged(QAction * Action)
{
    int Index = preampActs.indexOf(Action);     // ATT: kept per band (TuneMem.att), not per mode
    if(Index == 4)
    {
        // the former "+10dB" (LNA, no attenuation) of old settings and memories: 0 dB + LNA
        setLna(true);
        preampActs.at(3)->setChecked(true);
        Index = 3;
    }
    if(Index == ATT_AUTO_INDEX)
    {
        // Auto: starts from the attenuation of the manual setting it replaces
        if(!attAuto)
        {
            attAuto = true;
            autoMoving = false;
            autoLowBlock = false;
            autoLastStep = 0;
            autoN = 0;
            autoAttApply(qBound(-31, -cmdAtt, 0));
        }
        attButtonText();
    }
    else
    {
        autoAttFlush(false);
        attAuto = false;
        Index = qBound(0, Index, 3);
        attLastManual = Index;
        setManualAttState(Index);
        pSdrCtrl->setAttLna(cmdAtt, cmdLna);
        attButtonText();
    }
    pGraph->pGl->SetCalibrateK(0.0f);  // was 6.4 - SunSDR fitting; levels are dBFS now
}

// ---------------- ATT / LNA state, ATT Auto ----------------

// A menu index of a memory or of the settings: 0..3 = -30..0 dB, 4 = the former +10 dB (= 0 dB
// with the LNA), 5 = Auto; lna: -1 = keep, 0 / 1 = the LNA button
void MicronSDR::setAttIndex(int index, int lna)
{
    if(index == 4)
    {
        index = 3;
        if(lna < 0)
            lna = 1;
    }
    if(lna >= 0)
        setLna(lna != 0);
    if(index >= 0 && index < preampActs.size())
    {
        preampActs.at(index)->setChecked(true);
        OnPreampChanged(preampActs.at(index));
    }
}

// LNA button: on / off (UCP 36), kept per band like the ATT; not touched by ATT Auto
void MicronSDR::setLna(bool on)
{
    lnaOn = on;
    ui->pbLna->blockSignals(true);
    ui->pbLna->setChecked(on);
    ui->pbLna->blockSignals(false);
    if(cmdLna == on)
        return;
    cmdLna = on;
    cmdMs = MicronTrx::monoMs();
    // ATT Auto: a new level - new measurements, the attenuator stays where it is
    autoN = 0;
    autoSkip = pGraph->pGl->smoothSettleFrames();
    autoLastStep = 0;
    autoLowBlock = false;
    pSdrCtrl->setAttLna(cmdAtt, cmdLna);
    attButtonText();
}

// The attenuator of a manual menu index; the LNA is its own button
void MicronSDR::setManualAttState(int index)
{
    static const int attDb[4] = { 30, 20, 10, 0 };
    cmdAtt = attDb[qBound(0, index, 3)];
    cmdLna = lnaOn;
    cmdMs = MicronTrx::monoMs();
    autoN = 0;
}

void MicronSDR::attButtonText()
{
    if(attAuto)
        ui->pbPreamp->setText(cmdAtt > 0 ? QString("A-ATT-%1dB  ").arg(cmdAtt)     // A-ATT-12dB
                                         : QString("A-ATT 0dB  "));
    else
    {
        int i = qBound(0, attLastManual, 3);
        ui->pbPreamp->setText("ATT " + preampActs.at(i)->iconText().trimmed() + "  ");
    }
    ui->pbPreamp->setToolTip(QString("Attenuator %1 dB%2").arg(cmdAtt).arg(attAuto ? " (Auto)" : ""));
    attTargetOnScale();
}

// Panorama options -> Leveling -> Auto ATT: the target is the floor at the ADC; with the ATT /
// LNA compensation the scale shows the antenna level, the floor is drawn higher by the
// compensation - shown under the target ("on the scale: -105 dB"), follows every ATT step
void MicronSDR::attTargetOnScale()
{
    QLabel *l = pGraph->pGl->pPanOpt->lbAutoAttScale;
    if(!attComp)
    {
        l->setText("");
        return;
    }
    const float c = compDbFor(cmdAtt, cmdLna);
    l->setText(QString("On the scale: %1 dB").arg(qRound(pGraph->pGl->pPanOpt->sbAutoAttTarget->value() + c)));
}

// ATT Auto: the attenuator for the gain g (-31..0 dB), sent to the device with the LNA as it is
void MicronSDR::autoAttApply(int g)
{
    if(pSdrCtrl->isRemote() && pSdrCtrl->remoteAccess() == 2)
        return;                         // a viewer: the attenuator is the controller's
    g = qBound(-31, g, 0);
    autoGain = g;
    cmdAtt = -g;
    cmdLna = lnaOn;
    cmdMs = MicronTrx::monoMs();
    autoN = 0;                              // a new window with frames of the new level, after
    autoSkip = pGraph->pGl->smoothSettleFrames();   // the smoothed spectrum has settled
    pSdrCtrl->setAttLna(cmdAtt, cmdLna);
    attButtonText();
}

// Index of the level calibration (CalibrateLevel[], per ATT step) for the current state
int MicronSDR::calIndexNow()
{
    if(cmdLna)
        return 4;
    if(!attAuto)
        return qBound(0, attLastManual, 3);
    return cmdAtt >= 25 ? 0 : (cmdAtt >= 15 ? 1 : (cmdAtt >= 5 ? 2 : 3));
}

// Every tick: does the device report the attenuator / LNA it uses (then the frames carry the
// true level), and the S-meter compensation, switched when the samples of the new level have
// gone through the receiver DSP (the S-meter holds its reading meanwhile)
void MicronSDR::attStateTick()
{
    const qint64 now = MicronTrx::monoMs();
    int ea;
    bool el;
    qint64 since;
    pSdrCtrl->attEcho(&ea, &el, &since);
    if(ea >= 0 && ea == cmdAtt && el == cmdLna)
        echoTrusted = true;
    else if(ea < 0 || now - cmdMs > 1500)
        echoTrusted = false;                // no report, or the device does not report what it uses
    int sa = echoTrusted ? ea : cmdAtt;
    bool sl = echoTrusted ? el : cmdLna;
    qint64 st = echoTrusted ? since : cmdMs + 50;
    if(sa != smStateAtt || sl != smStateLna)
    {
        bool first = (smStateAtt < 0);
        smStateAtt = sa;
        smStateLna = sl;
        smCompPending = compDbFor(sa, sl);
        double delay = pDsp->quiskRxDelayMs() + pSdrCtrl->rxRingMs() + 40.0;
        smCompAtMs = first ? 0 : st + (qint64)delay;
        if(first)
            smComp = smCompPending;
    }
    if(smCompAtMs != 0 && now >= smCompAtMs)
        smCompAtMs = 0;
    if(smCompAtMs == 0)
        smComp = compDbFor(smStateAtt, smStateLna);     // also follows the Calibration settings
}

// ATT Auto, one frame shown on the panorama: its noise floor as the panorama automatic sees it
// (20th percentile of the visible smoothed spectrum, dB of the scale without the compensation),
// averaged over ~200 ms windows of frames made with the commanded level (after the smoothing
// has settled), then the step - a copy of the panorama automatic: it starts beyond the
// hysteresis, then goes all the way
void MicronSDR::autoAttMeasure(double floorDb, float gain)
{
    if(!attAuto)
        return;
    const qint64 now = MicronTrx::monoMs();
    if(TrxMode == TX || txSpectrumShown())
    {
        autoHoldUntilMs = now + 500;        // the TX relay changes the noise floor
        autoN = 0;
        return;
    }
    if(now < autoHoldUntilMs)
    {
        autoN = 0;
        return;
    }
    if(attPending)
    {
        // a step waits for the gap of the FT period: no measuring meanwhile (the level is old)
        autoN = 0;
        if(ftLevelGap())
            autoAttFlush(true);
        return;
    }
    // only frames of the commanded attenuator / LNA (the device dropped those made across a
    // change; without its report the frames are tagged with the command after 300 ms)
    if(fabs(gain - (float)gainOf(cmdAtt, cmdLna, lnaLevel)) > 0.01f || (!echoTrusted && now < cmdMs + 300))
        return;
    if(autoSkip > 0)
    {
        autoSkip--;                         // the smoothed spectrum still settles
        return;
    }
    if(autoN == 0)
    {
        autoAcc = 0.0;
        autoWinMs = now;
    }
    autoAcc += floorDb;
    autoN++;
    if(autoN < 2 || now - autoWinMs < 200)
        return;
    const double avg = autoAcc / autoN;
    autoN = 0;

    PanoramOpt *po = pGraph->pGl->pPanOpt;
    const double target = po->sbAutoAttTarget->value();
    const double hyst = po->sbAutoAttHyst->value();
    const double e = avg - target;

    // a step down (more attenuation) that did not lower the floor: the floor is the receiver's
    // own noise, the target is below it - no more attenuation (the step is taken back) until
    // the floor rises 3 dB or comes below the target
    if(autoLastStep < 0)
    {
        if(avg - autoLastAvg > 0.3*autoLastStep)        // fell by less than 30 % of the step
        {
            const int back = -autoLastStep;
            autoLowBlock = true;
            autoLowBlockAvg = avg;
            autoLastStep = 0;
            autoMoving = false;
            autoAttStep(autoGain + back);               // the gain before the useless step
            return;
        }
    }
    autoLastStep = 0;
    if(autoLowBlock && (e <= 0.0 || avg > autoLowBlockAvg + 3.0))
        autoLowBlock = false;

    if(fabs(e) > qMax(hyst, 0.75))
        autoMoving = true;
    else if(fabs(e) <= 0.5)
        autoMoving = false;
    if(!autoMoving)
        return;
    int dg = qBound(-6, (int)lround(-e), 6);
    if(dg < 0 && autoLowBlock)
    {
        autoMoving = false;
        return;
    }
    int g = qBound(-31, autoGain + dg, 0);
    if(dg == 0 || g == autoGain)
    {
        autoMoving = false;                 // within the half step, or at the end of the range
        return;
    }
    autoLastAvg = avg;
    autoLastStep = g - autoGain;
    autoAttStep(g);
}

// ATT Auto, a step of the level: while the FT decoder takes a period, the level must stay the
// same over it (one level setting a period; a step in it spoils the decode of the whole period)
// - the step waits for the gap: the decoding point passed, the next period not begun
void MicronSDR::autoAttStep(int g)
{
    if(!ftLevelGap())
    {
        attPending = true;
        attPendingG = g;
        autoN = 0;
        return;
    }
    attPending = false;
    autoAttApply(g);
}

// a step of the receiver level now harmless: no FT, settling after a new band, or the gap of the
// FT period (the decoding point passed, the next period not begun)
bool MicronSDR::ftLevelGap()
{
    return !ftOn || !pFt || ftSettling() || pFt->levelGap(QDateTime::currentMSecsSinceEpoch());
}

bool MicronSDR::ftSettling() const
{
    return ftOn && MicronTrx::monoMs() < ftSettleUntilMs;
}

// each panorama frame: FT on a new band (or just on) - 30 s for ATT Auto (and Auto RF) to settle
void MicronSDR::ftSettleCheck()
{
    if(!ftOn)
    {
        ftSettleBand = -1;
        ftSettleUntilMs = 0;
        ftRfPending = 1;
        return;
    }
    if(ftRfPending <= 0 && ftAgcHeld && ftLevelGap())
    {
        OptBands[CurrentBandIndex].RfGain = ftRfPending;   // the RF of ftLevelLoop, in the gap
        ftRfPending = 1;
        applyRfGain();
    }
    if(CurrentBandIndex == ftSettleBand)
        return;
    ftRfPending = 1;                    // (of the band before)
    ftSettleBand = CurrentBandIndex;
    ftSettleUntilMs = MicronTrx::monoMs() + 30000;
    autoMoving = true;                  // to the target (or the end of the range), not the hysteresis
    rfMoving = true;
    if(attPending)
        autoAttFlush(true);
    qDebug() << "FT: a new band - 30 s for ATT Auto / Auto RF";
}

// FT remote: the AGC of the server off (the decoder takes its audio: an AGC moving in a period
// spoils the weak signals); its fixed gain = max gain + RF (applyRfGain). The AGC choice is kept
// (OnAgcChanged applies Off meanwhile); the AGC button off until FT ends
void MicronSDR::ftAgcHold(bool on)
{
    if(on == ftAgcHeld)
        return;
    if(on && (!pSdrCtrl->isRemote() || pSdrCtrl->remoteAccess() == 2))
        return;                         // local: the decoder takes the IQ (no AGC in it); a viewer
    ftAgcHeld = on;
    ui->pbAgc->setEnabled(!on);
    if(on)
    {
        QAction *off = pMenuAgc->actions().at(0);
        off->setChecked(true);
        ui->pbAgc->setText(off->iconText() + "    ");
        dspRx()->SetRxAgc((AGCMODE)0);
        applyRfGain();
        qDebug() << "FT: remote - the AGC of the server off, the noise to" << FT_NOISE_DB << "dBFS";
    }
    else
    {
        const int i = OptBands[CurrentBandIndex].Mode[OptBands[CurrentBandIndex].CurrentModeIndex].cbAgcIndex;
        OnAgcChanged(pMenuAgc->actions().at(qBound(0, i, pMenuAgc->actions().size() - 1)));
    }
}

// FT remote, a period decoded: the level at the decoder input (FtUnit, the noise in 3000 Hz) to
// FT_NOISE_DB by RF (the fixed gain of the server), at most 6 dB a period, not within 3 dB;
// now, at the decoding point (the gap of the period). Not while settling, nor on the period just
// after it (partly in it), nor on a period with our transmission (no receiver audio)
void MicronSDR::ftLevelLoop(int decodeMs)
{
    if(!ftAgcHeld || !pFt || decodeMs < 0 || TrxMode == TX)
        return;
    const qint64 now = MicronTrx::monoMs();
    const int P = FtUnit::periodMs(pFt->settings().mode);
    if(now < ftSettleUntilMs + P || now - ftLastTxMs < P + 2000)
        return;
    const double noise = pFt->levelDb();
    if(noise < -150.0)
        return;
    // (the audio of the server as IQ: I = Q = the audio - the decoder's USB takes it 3 dB down)
    const double e = FT_NOISE_DB - (noise + 3.0);
    if(fabs(e) <= 3.0)
        return;
    const int rf0 = OptBands[CurrentBandIndex].RfGain;
    const int rf = qBound((int)RF_ATT_MIN, rf0 + qBound(-6, (int)lround(e), 6), 0);
    if(rf == rf0)
        return;
    ftRfPending = rf;                   // (the decode ends late in the period: set in the next gap)
    qDebug().noquote() << QString("FT: decoder input %1 dBFS, target %2: RF %3 -> %4 dB")
                          .arg(noise, 0, 'f', 1).arg(FT_NOISE_DB).arg(rf0).arg(rf);
}

void MicronSDR::autoAttFlush(bool apply)
{
    if(!attPending)
        return;
    attPending = false;
    if(apply && attAuto)
        autoAttApply(attPendingG);
    else
        autoLastStep = 0;               // not made: nothing to check after it
}

void MicronSDR::OnAgcChanged(QAction * Action)
{
    if(ftAgcHeld)
    {
        // FT remote: the AGC stays off (a band / mode change would bring its choice back); the
        // choice of the mode group is not touched
        QAction *off = pMenuAgc->actions().at(0);
        off->setChecked(true);
        ui->pbAgc->setText(off->iconText() + "    ");
        dspRx()->SetRxAgc((AGCMODE)0);
        applyRfGain();
        return;
    }
    ui->pbAgc->setText(Action->iconText() + "    ");
    int Index = pMenuAgc->actions().indexOf(Action);
    indexAgc = Index;
    dspRx()->SetRxAgc((AGCMODE)Index);
    // the AGC speed of the whole mode group (LSB = USB, CWL = CWU, ...)
    {
        const int g = modeGroupOf(OptBands[CurrentBandIndex].CurrentModeIndex);
        for(int k = 0; k < NUM_MODES; k++)
            if(modeGroupOf(k) == g)
                OptBands[CurrentBandIndex].Mode[k].cbAgcIndex = Index;
    }
    // the RF slider is the same with AGC on and off (AGC off: fixed gain = max gain + RF)
    applyRfGain();
}

// Options -> DSP: the AGC settings of mode group g into the widgets (and so into the receiver)
void MicronSDR::loadAgcGroup(int g)
{
    static const char *names[MODE_GROUPS] = { "AM/SAM", "LSB/USB", "CW", "FM", "DIG", "FDV" };
    if(g < 0 || g >= MODE_GROUPS)
        return;
    agcGrpNow = g;
    agcGrpLoading = true;               // the widget signals must not store half-loaded values
    const AgcGrp a = agcGrp[g];
    pOpt->sbQAgcMax->setValue(a.maxGain);
    pOpt->sbQAgcNoise->setValue(a.noise);
    pOpt->sbAgcLookMs->setValue(a.lookMs);
    pOpt->chbQAgcAutoRf->setChecked(a.autoRf);
    pOpt->chbQAgcNormNoise->setChecked(a.norm);
    agcGrpLoading = false;
    pOpt->ui.groupBox_18->setTitle(QString("AGC (%1):").arg(names[g]));
    {
        // FreeDV: no Auto RF (see autoRfMeasure)
        const bool fdv = (g == modeGroupOf(FDV));
        pOpt->chbQAgcAutoRf->setEnabled(!fdv);
        pOpt->sbQAgcNoise->setEnabled(!fdv);
        pOpt->chbQAgcNormNoise->setEnabled(!fdv);
    }
    rfMoving = pOpt->chbQAgcAutoRf->isChecked();
    applyRfGain();
}

void MicronSDR::storeAgcGroup()
{
    if(agcGrpLoading || agcGrpNow < 0 || agcGrpNow >= MODE_GROUPS)
        return;
    AgcGrp &a = agcGrp[agcGrpNow];
    a.maxGain = pOpt->sbQAgcMax->value();
    a.noise = pOpt->sbQAgcNoise->value();
    a.lookMs = pOpt->sbAgcLookMs->value();
    a.autoRf = pOpt->chbQAgcAutoRf->isChecked();
    a.norm = pOpt->chbQAgcNormNoise->isChecked();
}

// RF slider: moves the input of the AGC against its characteristic. The AGC holds signals at
// its level and gives weaker ones (and the noise) at most the max gain; RF lowers that gain, so
// the noise of a noisy band goes back below the AGC level by as many dB as it came up.
// With AGC off the same gain is the fixed gain.
void MicronSDR::applyRfGain()
{
    const int rf = qBound((int)RF_ATT_MIN, OptBands[CurrentBandIndex].RfGain, 0);
    const double g = pOpt->sbQAgcMax->value() + rf;
    ui->slAgc->blockSignals(true);
    ui->slAgc->setValue(rf);
    ui->slAgc->blockSignals(false);
    dspRx()->SetRxAgcTop(g);
    // FT remote: the noise of the server's audio at FT_NOISE_DB, not at the Noise target - with
    // the AGC off its receiver still holds the output under 0.7 (QUISK), and a strong station near
    // that pulled the gain (and the noise of the whole period) down; 47 dB of headroom so
    dspRx()->SetFixedAgc(ftAgcHeld ? qBound(-20.0, g + FT_NOISE_DB - pOpt->sbQAgcNoise->value(), 140.0) : g);
}

// The RF slider moved by the user (mouse, keys, encoder): the AGC gets it at once. With Auto RF
// on, the automatic brings it back afterwards (a check of the automatic).
void MicronSDR::onRfSlider(int val)
{
    OnAgc(val);
    if(pOpt->chbQAgcAutoRf->isChecked())
    {
        rfMoving = true;
        rfN = 0;
    }
}

// Auto RF. One target: Options -> DSP -> AGC -> Noise = how loud the noise sounds against the AGC
// level (the loudest signals). The noise is the panorama noise floor (the value ATT Auto uses,
// without the level calibration of the ATT position: the noise at the ADC), averaged over 500 ms
// windows of frames made with the commanded ATT / LNA. Its loudness in the receiver is
// floor + K for a 2.4 kHz filter, K learned while listening: the noise of the SSB filter output
// before NR (QRxChain, 20th percentile of 2.7 s) against the floor at the same time; K follows
// lower values quickly and higher ones slowly (a signal in the filter raises the noise reading).
// RF = the gain for the target - max gain, 0 .. -60 dB. The slider starts beyond 3 dB, follows to
// within 0.5 dB, at most 3 dB per window (6 dB/s): slower than the AGC.
void MicronSDR::autoRfMeasure(double floorDb, float gain)
{
    const qint64 now = MicronTrx::monoMs();
    if(ftAgcHeld && !ftSettling())
    {
        rfN = 0;                        // FT remote: RF by the decoder input level (ftLevelLoop)
        return;
    }
    if(TrxMode == TX || txSpectrumShown())
    {
        rfN = 0;
        rfFloorValid = false;
        rfLearnHoldMs = now + 4000;         // the receiver noise reading still has TX blocks
        return;
    }
    // only frames of the commanded attenuator / LNA (a step changes the floor at once)
    if(fabs(gain - (float)gainOf(cmdAtt, cmdLna, lnaLevel)) > 0.01f || (!echoTrusted && now < cmdMs + 300))
    {
        rfN = 0;
        return;
    }
    if(rfN == 0)
    {
        rfAcc = 0.0;
        rfWinMs = now;
    }
    rfAcc += floorDb;
    rfN++;
    if(rfN < 2 || now - rfWinMs < 500)
        return;
    const double floorAvg = rfAcc / rfN;               // the scale of ATT Auto
    const double floorRaw = floorAvg - CalibrateLevel[calIndexNow()];
    rfN = 0;
    rfFloorLast = floorRaw;
    rfFloorValid = true;

    // FreeDV: no Auto RF (the RF stays where it is) and no learning of K - the receiver noise
    // reading would take the steady modem signal for noise
    if(dspRx()->SdrMode == FDV)
    {
        rfMoving = false;
        rfLearnHoldMs = now + 4000;
        return;
    }
    // learning K: not for 4 s after a change of ATT / LNA or of the filter (the receiver noise
    // reading covers the last 2.7 s)
    DspUnit *d = dspRx();
    const double bw = d->quiskFilterBwHz();
    if(fabs(gain - rfLastGain) > 0.01f || fabs(bw - rfLastBw) > 1.0)
    {
        rfLastGain = gain;
        rfLastBw = bw;
        rfLearnHoldMs = now + 4000;
    }
    // a signal in the filter (the panorama: a bin 10 dB above the noise floor in the passband - a
    // carrier, a station, a modem): K is not learned meanwhile (it would take the signal for noise)
    const double pk = pGraph->pGl->peakInPassband();
    const bool sigInFilter = pk > 10.0;
    if(now >= rfLearnHoldMs && d->quiskRx() && d->quiskSsbDemod() && bw > 50.0 && !sigInFilter)
    {
        const double n = d->quiskAgcInNoiseDb();
        if(n > -190.0)
        {
            const double kObs = n + 10.0 * log10(2400.0 / bw) - floorRaw;
            rfKObsLast = kObs;
            if(!rfKValid)
            {
                rfK = kObs;
                rfKValid = true;
            }
            else if(kObs < rfK)
                rfK += 0.5 * (kObs - rfK);      // lower: at once (the noise alone)
            else if(kObs < rfK + 6.0)
                rfK += 0.03 * (kObs - rfK);     // a little higher: slowly
            // more than 6 dB higher: a signal in the filter (a carrier, a steady modem, the
            // interference) - not noise, not learned at once: it pulled K up and the RF down to
            // -60 dB. But all the time for 20 s (the lowest reading of them still 6 dB up): K is
            // wrong (learned with another device, another scale) - the lowest one taken.
            if(kObs < rfK + 6.0)
                rfHighSinceMs = 0;
            else if(rfHighSinceMs == 0)
            {
                rfHighSinceMs = now;
                rfHighMin = kObs;
            }
            else
            {
                rfHighMin = qMin(rfHighMin, kObs);
                if(now - rfHighSinceMs >= 20000)
                {
                    qDebug().noquote() << QString("Auto RF: K %1 -> %2 (the noise above it for 20 s)")
                                          .arg(rfK, 0, 'f', 1).arg(rfHighMin, 0, 'f', 1);
                    rfK = rfHighMin;
                    rfHighSinceMs = 0;
                    rfMoving = true;
                }
            }
        }
    }
    else
        rfHighSinceMs = 0;
    if(now - rfLogMs >= 5000)
    {
        rfLogMs = now;
        qDebug().noquote() << QString("Auto RF %1: floor %2 dBFS, K %3 (seen %4), RF %5 dB, want %6 dB, peak in filter %7 dB%8")
            .arg(pOpt->chbQAgcAutoRf->isChecked() ? "on" : "off")
            .arg(floorRaw, 0, 'f', 1).arg(rfKValid ? rfK : 0.0, 0, 'f', 1).arg(rfKObsLast, 0, 'f', 1)
            .arg(OptBands[CurrentBandIndex].RfGain)
            .arg(rfKValid ? rfWantNoise(floorRaw, bw) : 0.0, 0, 'f', 1)
            .arg(pk, 0, 'f', 1).arg(sigInFilter ? " (a signal: K not learned)" : "");
    }
    if(!pOpt->chbQAgcAutoRf->isChecked())
        return;

    // Auto RF and ATT Auto are independent: ATT holds the noise floor of the ADC (the panorama)
    // at its target, RF holds the noise loudness (the AGC gain) at the Noise target. The floor
    // used here is the one measured after the attenuator, so an ATT step is followed by RF (the
    // noise in the speakers stays the same); RF does not change the floor, so the two never
    // work against each other.
    if(!rfKValid)
        return;
    const double want = rfWantNoise(floorRaw, bw);
    const int rf = OptBands[CurrentBandIndex].RfGain;
    const double e = want - rf;
    if(fabs(e) > 3.0)
        rfMoving = true;
    else if(fabs(e) <= 0.5)
        rfMoving = false;
    if(!rfMoving)
        return;
    int dl = qBound(-3, (int)lround(e), 3);
    if(dl == 0)
    {
        rfMoving = false;
        return;
    }
    OptBands[CurrentBandIndex].RfGain = qBound((int)RF_ATT_MIN, rf + dl, 0);
    applyRfGain();                      // the slider moves (no manual-move signal)
}

// Auto RF without ATT Auto: the RF for the Noise target (see autoRfMeasure)
double MicronSDR::rfWantNoise(double floorRaw, double bw)
{
    // the target is for a 2.4 kHz filter: a narrower filter (CW) lets less noise through and
    // sounds quieter, a wider one (AM) louder - as on any receiver. Normalized noise: the noise
    // of the filter on now is held at the target (the same loudness in every filter).
    double noiseIn = floorRaw + rfK;
    if(pOpt->chbQAgcNormNoise->isChecked() && bw > 50.0)
        noiseIn += 10.0 * log10(bw / 2400.0);
    const double gainWant = pOpt->sbQAgcNoise->value() + QRxChain::agcMaxOutDb() - noiseIn;
    return qBound((double)RF_ATT_MIN, gainWant - pOpt->sbQAgcMax->value(), 0.0);
}

void MicronSDR::OnStepChanged(QAction * Action)
{
    ui->pbStep->setText(Action->iconText() + "    ");
    int Index = pMenuStep->actions().indexOf(Action);
    pGraph->pGl->SetStepDDS(Index);
    if(Index >= 0)                          // the live Step of this mode group
        liveStep[modeGroupOf(pModeBut->checkedId())] = Index;
}

void MicronSDR::OnStepChanged(int val)
{
    pMenuStep->actions().at(val)->setChecked(true);
    ui->pbStep->setText(pAgStep->checkedAction()->iconText() + "    ");
    pGraph->pGl->SetStepDDS(val);
    liveStep[modeGroupOf(pModeBut->checkedId())] = val;     // the live Step of this mode group
}

// ---- Tuning memories ------------------------------------------------------------------------
// Frequency groups (by the band plan, the only source of the band edges):
//   0 amateur (CW / phone / data / all modes / 60 m channels), 1 broadcast, 2 other -
//   only for the band buttons (which one is lit) and the CW tone; they have no memory.
// Mode groups: 0 AM / SAM / DSB, 1 LSB / USB, 2 CWL / CWU, 3 NFM, 4 DIGL / DIGU, 5 FDV.
// The LIVE state: the mode, the Step of each mode group (liveStep) and the filter of each mode
// (OptBands[CurrentBandIndex].Mode[]: FilterIndex, VarFilterL / VarFilterH - carried over to the
// new band index when the band changes, so it is one live table). The user's changes go into
// the live state only.
// MEMORIES (TuneMem = frequency + a copy of the live state), one per zone (zoneOf): each
// amateur band (its band button 160 .. 10 m), each broadcast band (its SWL button) and GEN
// (everything else, as one more band).
//   - A band button press: the live state is saved into the memory of the receiver's zone; then
//     the pressed button's memory is loaded, with its frequency.
//   - Free tuning into another zone: the memory of the new zone is loaded (not its frequency),
//     nothing is saved - applyBandZone.
//   - Nothing else writes a memory. Negative frequencies by |f|.
int MicronSDR::freqGroupOf(int freq)
{
    double hz = fabs((double)freq);
    bool bc = false;
    const QVector<BandPlanItem> &bp = bandPlan();
    for(int b = 0; b < bp.size(); b++)
    {
        const BandPlanItem &e = bp[b];
        if(hz < e.startHz || hz > e.endHz)
            continue;
        if(e.zone == BZ_HAM)
            return 0;
        if(e.zone == BZ_BC)
            bc = true;
    }
    return bc ? 1 : 2;
}

int MicronSDR::modeGroupOf(int mode)
{
    switch(mode)
    {
    case LSB: case USB:   return 1;
    case CWL: case CWU:   return 2;
    case FMN:             return 3;
    case DIGL: case DIGU: return 4;
    case FDV:            return 5;
    default:              return 0;     // AM, SAM, DSB
    }
}

void MicronSDR::clearMem(TuneMem &m)
{
    m.freq = 0;
    m.mode = -1;
    for(int k = 0; k < MODE_GROUPS; k++)
        m.step[k] = -1;
    m.modesSet = false;
    memset(m.modes, 0, sizeof(m.modes));
    m.rfGain = 1;                           // not set
    m.pitch = -1;
    m.dds = 0;
    m.zoom = 0.0;
    m.zpos = 0.0;
    m.bsRate = -1;
    m.att = -1;
    m.lna = -1;
    m.bsCenter = 0;
    m.vol = -1;                             // v341: the recall extras, not set
    m.rit = m.xit = -1;
    m.ritHz = m.xitHz = 0;
    m.split = -1;
    m.vfoB = 0;
    m.rx2On = -1;
    m.rx2Vol = m.rx2Bal = -1;
    m.txLo = m.txHi = 0;
}

QString MicronSDR::memToString(const TuneMem &m)
{
    QStringList l;
    l << QString::number(m.freq) << QString::number(m.mode);
    for(int k = 0; k < MODE_GROUPS; k++)
        l << QString::number(m.step[k]);
    // RF: "r<dB>" (older memories: the maximum AGC gain as a number)
    l << (m.rfGain <= 0 ? QString("r%1").arg(m.rfGain) : QString("-1")) << QString::number(m.pitch) << QString::number(m.modesSet ? 1 : 0);
    for(int k = 0; k < NUM_MODES; k++)
    {
        const OPT_MODE &o = m.modes[k];
        l << QString::number(o.cbPreampIndex) << QString::number(o.cbAgcIndex)
          << QString::number(o.BinEnable) << QString::number(o.NrEnable) << QString::number(o.AnfEnable)
          << QString::number(o.Nb1Enable) << QString::number(o.Nb2Enable)
          << QString::number(o.SqlEnable) << QString::number(o.SqlValue)
          << QString::number(o.GateEnable) << QString::number(o.GateValue)
          << QString::number(o.CompEnable) << QString::number(o.CompValue)
          << QString::number(o.CpdrEnable) << QString::number(o.CpdrValue)
          << QString::number(o.FilterIndex) << QString::number(o.VarFilterH) << QString::number(o.VarFilterL);
    }
    l << QString::number(m.dds) << QString::number(m.zoom, 'g', 12) << QString::number(m.zpos, 'g', 12)
      << QString::number(m.bsRate) << QString::number(m.bsCenter);
    l << QString::number(m.att);           // ATT of the band (the per-mode preamp above is not used)
    l << QString::number(m.lna);           // LNA of the band
    // v341: the recall extras (12)
    l << QString::number(m.vol) << QString::number(m.rit) << QString::number(m.ritHz)
      << QString::number(m.xit) << QString::number(m.xitHz) << QString::number(m.split)
      << QString::number(m.vfoB) << QString::number(m.rx2On) << QString::number(m.rx2Vol)
      << QString::number(m.rx2Bal) << QString::number(m.txLo) << QString::number(m.txHi);
    return l.join(",");
}

void MicronSDR::memFromString(TuneMem &m, const QString &str)
{
    // format: freq, mode, Step x6, RF gain, CW tone, modes set, 12 modes x 18 (OPT_MODE),
    // view x5 (dds, zoom, pivot, band scope rate, centre). Older formats (filters only): the
    // frequency, mode, Steps and view are taken, the per-mode settings start empty.
    clearMem(m);
    QStringList l = str.split(",");
    const int oldBase = 2 + MODE_GROUPS + 3*NUM_MODES;
    const int newSize = 2 + MODE_GROUPS + 3 + 18*NUM_MODES + 5;
    const bool hasExtra = (l.size() == newSize + 2 + 12);  // v341: + the recall extras
    bool hasLna = (l.size() == newSize + 2) || hasExtra;   // + ATT, LNA of the band
    bool hasAtt = (l.size() == newSize + 1) || hasLna;   // + ATT of the band
    bool isNew = (l.size() == newSize) || hasAtt;
    if(!isNew && l.size() != oldBase && l.size() != oldBase + 5)
        return;                             // none / an unknown format: empty
    int i = 0;
    m.freq = l.at(i++).toInt();
    int v = l.at(i++).toInt();
    m.mode = (v == DRM) ? AM : ((v >= 0 && v <= SAM) ? v : -1);
    for(int k = 0; k < MODE_GROUPS; k++)
    {
        v = l.at(i++).toInt();
        m.step[k] = (v >= 0 && v <= 18) ? v : -1;
    }
    if(isNew)
    {
        {
            const QString rf = l.at(i++);
            if(rf.startsWith('r'))
                m.rfGain = qBound((int)RF_ATT_MIN, rf.mid(1).toInt(), 0);
            else if(rf.toInt() >= 0)
                m.rfGain = qBound((int)RF_ATT_MIN, rf.toInt() - 120, 0);     // older: max gain
        }
        m.pitch = l.at(i++).toInt();
        m.modesSet = l.at(i++).toInt() != 0;
        for(int k = 0; k < NUM_MODES; k++)
        {
            OPT_MODE &o = m.modes[k];
            o.cbPreampIndex = l.at(i++).toInt();
            o.cbAgcIndex = l.at(i++).toInt();
            o.BinEnable = l.at(i++).toInt() != 0;
            o.NrEnable = l.at(i++).toInt() != 0;
            o.AnfEnable = l.at(i++).toInt() != 0;
            o.Nb1Enable = l.at(i++).toInt() != 0;
            o.Nb2Enable = l.at(i++).toInt() != 0;
            o.SqlEnable = l.at(i++).toInt() != 0;
            o.SqlValue = l.at(i++).toInt();
            o.GateEnable = l.at(i++).toInt() != 0;
            o.GateValue = l.at(i++).toInt();
            o.CompEnable = l.at(i++).toInt() != 0;
            o.CompValue = l.at(i++).toInt();
            o.CpdrEnable = l.at(i++).toInt() != 0;
            o.CpdrValue = l.at(i++).toInt();
            o.FilterIndex = qBound(0, l.at(i++).toInt(), 8);
            o.VarFilterH = l.at(i++).toInt();
            o.VarFilterL = l.at(i++).toInt();
        }
    }
    else
        i += 3*NUM_MODES;                   // old: filters only - dropped
    if(i + 5 <= l.size())                   // the view
    {
        m.dds = l.at(i++).toInt();
        m.zoom = l.at(i++).toDouble();
        m.zpos = l.at(i++).toDouble();
        m.bsRate = l.at(i++).toInt();
        m.bsCenter = l.at(i++).toLongLong();
        if(m.zoom < 1.0)
            m.zoom = 0.0;
    }
    if(hasAtt && i < l.size())
    {
        int a = l.at(i++).toInt();
        m.att = (a >= 0 && a <= ATT_AUTO_INDEX) ? a : -1;     // 5 ATT steps + Auto (checked again where it is used)
    }
    if(hasLna && i < l.size())
    {
        int a = l.at(i++).toInt();
        m.lna = (a == 0 || a == 1) ? a : -1;
    }
    if(hasExtra && i + 12 <= l.size())
    {
        m.vol = l.at(i++).toInt();
        m.rit = l.at(i++).toInt();
        m.ritHz = l.at(i++).toInt();
        m.xit = l.at(i++).toInt();
        m.xitHz = l.at(i++).toInt();
        m.split = l.at(i++).toInt();
        m.vfoB = l.at(i++).toInt();
        m.rx2On = l.at(i++).toInt();
        m.rx2Vol = l.at(i++).toInt();
        m.rx2Bal = l.at(i++).toInt();
        m.txLo = l.at(i++).toInt();
        m.txHi = l.at(i++).toInt();
    }
    if(m.att == 4)                          // the former "+10dB": 0 dB + LNA
    {
        m.att = 3;
        if(m.lna < 0)
            m.lna = 1;
    }
}

// The live state (+ freq) into a memory
void MicronSDR::captureMem(TuneMem &m, int freq)
{
    int mode = pModeBut->checkedId();
    if(pAgStep && pAgStep->checkedAction() && mode >= 0)
        liveStep[modeGroupOf(mode)] = pMenuStep->actions().indexOf(pAgStep->checkedAction());
    m.freq = freq;
    if(mode >= 0)
        m.mode = mode;
    for(int k = 0; k < MODE_GROUPS; k++)
        if(liveStep[k] >= 0)
            m.step[k] = liveStep[k];
    // per mode: preamp, AGC mode, NR / ANF / NB / NB2 / BIN, SQL, Gate, Comp, Cpdr, filter
    for(int k = 0; k < NUM_MODES; k++)
        m.modes[k] = OptBands[CurrentBandIndex].Mode[k];
    m.modesSet = true;
    m.rfGain = OptBands[CurrentBandIndex].RfGain;
    m.att = preampActs.indexOf(pAgPreamp->checkedAction());     // ATT: per band, not per mode
    m.lna = lnaOn ? 1 : 0;                                      // LNA: per band
    if(freqGroupOf(freq) == 0)              // the CW tone: amateur frequencies only
        m.pitch = OptBands[CurrentBandIndex].Pitch;
    // v341: as AetherSDR's recall snapshot - the volume, RIT / XIT, split and VFO B, RX2 (on,
    // volume, balance), the SSB TX filter
    m.vol = ui->slVol->value();
    m.rit = ui->pbRitOn->isChecked() ? 1 : 0;
    m.ritHz = ui->sbRit->value();
    m.xit = ui->pbXitOn->isChecked() ? 1 : 0;
    m.xitHz = ui->sbXit->value();
    m.split = ui->pbSplit->isChecked() ? 1 : 0;
    m.vfoB = pVfoB->value();
    m.rx2On = rx2Running ? 1 : 0;
    m.rx2Vol = ui->slRx2Vol->value();
    m.rx2Bal = ui->slRx2Bal->value();
    m.txLo = pOpt->ui.sbTxInFilterFreqSsb->value();
    m.txHi = pOpt->ui.sbTxOutFilterFreqSsb->value();
}

// v341: the rest of a button memory into the receiver, after its frequency, mode and filters
// (recallButton): the volume, RIT / XIT, the SSB TX filter, VFO B and split, RX2 (on, volume,
// balance) - each only when the memory has it (older memories: unchanged)
void MicronSDR::applyRecallExtras(const TuneMem &m)
{
    if(m.vol >= 0)
        onVolSlider(m.vol);
    if(m.rit >= 0)
    {
        ui->sbRit->setValue(m.ritHz);
        ui->pbRitOn->setChecked(m.rit == 1);
    }
    if(m.xit >= 0)
    {
        ui->sbXit->setValue(m.xitHz);
        ui->pbXitOn->setChecked(m.xit == 1);
    }
    if(m.txLo > 0 && m.txHi > m.txLo)
    {
        pOpt->ui.sbTxInFilterFreqSsb->setValue(m.txLo);
        pOpt->ui.sbTxOutFilterFreqSsb->setValue(m.txHi);
    }
    if(m.vfoB > 0)
        pVfoB->setValue(m.vfoB);
    if(m.split >= 0 && pTxSplitPb->button(m.split))
    {
        pTxSplitPb->button(m.split)->setChecked(true);
        OnSwitchVfo(m.split);
    }
    if(m.rx2On >= 0 && (m.rx2On == 1) != (bool)rx2Running)
        OnRx2(m.rx2On == 1);                // RX2 on only in an amateur band (OnRx2 checks)
    if(m.rx2Vol >= 0)
        ui->slRx2Vol->setValue(m.rx2Vol);
    if(m.rx2Bal >= 0)
        ui->slRx2Bal->setValue(m.rx2Bal);
}

// A memory into the live state (its set fields only); the filters into the table of band.
// Returns the mode (that of the memory, else mode).
int MicronSDR::loadMem(const TuneMem &m, int band, int mode)
{
    for(int k = 0; k < MODE_GROUPS; k++)
        if(m.step[k] >= 0)
            liveStep[k] = m.step[k];
    if(m.modesSet)
    {
        int nPre = preampActs.size();
        int nAgc = pMenuAgc ? pMenuAgc->actions().size() : 0;
        for(int k = 0; k < NUM_MODES; k++)
        {
            OPT_MODE o = m.modes[k];
            if(o.cbPreampIndex < 0 || o.cbPreampIndex >= nPre)
                o.cbPreampIndex = OptBands[band].Mode[k].cbPreampIndex;
            if(o.cbAgcIndex < 0 || o.cbAgcIndex >= nAgc)
                o.cbAgcIndex = OptBands[band].Mode[k].cbAgcIndex;
            OptBands[band].Mode[k] = o;
        }
    }
    if(m.rfGain <= 0)
        OptBands[band].RfGain = m.rfGain;
    if(m.pitch > 0)
        OptBands[band].Pitch = m.pitch;
    return (m.mode >= 0) ? m.mode : mode;
}

// The live filter table moves with the band index
void MicronSDR::carryFilters(int from, int to)
{
    // the whole live state moves with the band index: volume (global), RF gain, CW tone and
    // the per-mode settings - the band index itself keeps nothing of its own
    if(from == to || from < 0 || to < 0)
        return;
    OptBands[to].Volume = OptBands[from].Volume;
    OptBands[to].RfGain = OptBands[from].RfGain;
    OptBands[to].Pitch = OptBands[from].Pitch;
    for(int k = 0; k < NUM_MODES; k++)
        OptBands[to].Mode[k] = OptBands[from].Mode[k];
}

// The live Step of the current mode group (not set yet: the current Step is taken)
void MicronSDR::applyLiveStep()
{
    if(!pMenuStep || !pAgStep || !pAgStep->checkedAction())
        return;
    int mg = modeGroupOf(pModeBut->checkedId());
    int cur = pMenuStep->actions().indexOf(pAgStep->checkedAction());
    if(liveStep[mg] < 0 || liveStep[mg] > 18)
        liveStep[mg] = cur;
    else if(liveStep[mg] != cur)
        OnStepChanged(liveStep[mg]);
}

// Free tuning: the receiver at freq; entering another frequency group loads its memory
// Memory zones: every amateur band (its band button), every broadcast band (its SWL button)
// and GEN (all other frequencies) - each has its own memory. Amateur first where they overlap.
int MicronSDR::zoneOf(int freq)
{
    int b = hamBandOf(freq);
    if(b >= 0 && b < BAND_COUNT)
        return b;
    int s = swlBandOf(freq);
    if(s >= 0)
        return ZONE_SWL + s;
    return BANDGEN;
}

MicronSDR::TuneMem &MicronSDR::zoneMem(int zone)
{
    if(zone >= ZONE_SWL && zone < ZONE_SWL + SWL_BANDS)
        return swlMem[zone - ZONE_SWL];
    if(zone < 0 || zone >= BAND_COUNT)
        zone = BANDGEN;
    return btnMem[zone];
}

// Free tuning into another zone (another amateur band, broadcast band, GEN): the memory of the
// new zone is loaded (mode, filters, Step, ATT - not its frequency). Nothing is saved here: after
// running freely across a band the frequency is its edge and the mode / filters are random -
// memories are written only by a band button press (saveMemories)
void MicronSDR::applyBandZone(int freq)
{
    if(memBusy)
        return;
    int z = zoneOf(freq);
    if(z == curZone)
    {
        zoneLastFreq = freq;
        return;
    }
    if(rxFocus == 1)
        setRxFocus(0);          // the controls must hold RX1 before its memories are used
    memBusy = true;
    curZone = z;
    zoneLastFreq = freq;
    updateTxLevel();                        // the Drive (and the power correction) of this band
    const TuneMem &m = zoneMem(z);
    int cur = pModeBut->checkedId();
    int md = loadMem(m, CurrentBandIndex, cur);
    if(m.mode < 0 && z >= ZONE_SWL)
        md = AM;                // a broadcast band never visited: AM
    if(md < 0 || md == DRM)
        md = AM;
    qDebug() << "MicronSDR: applyBandZone: zone" << z << "freq" << freq << "-> mode" << md;
    if(indexAgc != 0)
        OnAgc(OptBands[CurrentBandIndex].RfGain);   // RF gain (AGC on; AGC off: one level)
    OnChangeMode(md);                       // the mode, its settings, filter, CW tone, Step
    if((m.att >= 0 && m.att < preampActs.size()) || m.lna >= 0)
        setAttIndex(m.att, m.lna);                  // ATT and LNA of the band
    memBusy = false;
}

// A band button press: save the live state into the memories of the receiver's zone
void MicronSDR::saveMemories()
{
    int f = pGraph->pGl->GetDDSFreq() + pGraph->pGl->GetFilter();
    TuneMem &m = zoneMem(zoneOf(f));        // its band (amateur / broadcast) or GEN
    captureMem(m, f);
    captureView(m);
    slotSave(slotNow());                    // the mode memory of this band too
}

// The view into a button memory: panorama centre, zoom and pivot, band scope rate and centre
void MicronSDR::captureView(TuneMem &m)
{
    m.dds = pGraph->pGl->GetDDSFreq();
    m.zoom = pGraph->pGl->GetScaleGrid();
    m.zpos = pGraph->pGl->zoomPos();
    m.bsRate = pSdrCtrl->panoramaRate();
    m.bsCenter = pSdrCtrl->panoramaCenter();
}

// Load a button memory (over its frequency group's memory) and tune to freq
void MicronSDR::recallButton(const TuneMem &m, int freq)
{
    memBusy = true;
    int band = hamBandOf(freq);
    if(band < 0)
        band = BANDGEN;
    carryFilters(CurrentBandIndex, band);
    int mode = pModeBut->checkedId();
    mode = loadMem(m, band, mode);
    if(m.mode < 0 && zoneOf(freq) >= ZONE_SWL)
        mode = AM;                          // a broadcast band never visited: AM
    if(mode < 0 || mode == DRM)
        mode = AM;
    // the view as it was: the receiver at its old place on the screen (panorama centre), the
    // zoom and its pivot, the band scope rate and centre - only with the memory's own frequency
    if(m.zoom >= 1.0 && m.freq == freq)
    {
        FilterPosFreq = freq - m.dds;
        pGraph->pGl->SetFilter(FilterPosFreq);
        pGraph->pGl->setViewState(m.zoom, m.zpos);
        pSdrCtrl->setPanoramaState(m.bsCenter, m.bsRate);
    }
    OptBands[band].MainFreq = freq;
    OptBands[band].CurrentModeIndex = mode;
    selectBand(band, BAND_LIVE);            // tunes; the mode with its filter and Step
    if((m.att >= 0 && m.att < preampActs.size()) || m.lna >= 0)
        setAttIndex(m.att, m.lna);                  // ATT and LNA of the band (amateur, broadcast, GEN)
    applyRecallExtras(m);                   // v341: volume, RIT / XIT, split, VFO B, RX2, TX filter
    memBusy = false;
}

// ---- Quick memories (v340) ------------------------------------------------------------------
// The button Quick Mem at the top of the side panel (the tab title "Memory" gone) stores the
// receiver's frequency with everything a band button keeps (captureMem: the mode, the Step of
// each mode group, per mode the preamp, AGC, BIN / NR / ANF / NB / NB2, SQL, Gate, Comp, Cpdr and
// the filter; the RF gain, ATT, LNA, the CW tone; captureView: the panorama centre, zoom and its
// pivot, the band scope rate and centre) - as a quick memory of AetherSDR keeps its receiver,
// AGC, NB / NR, squelch, RF gain, view and rate. A button for each, the frequency on it, its
// colour of the band plan at that frequency (AetherSDR: the colour mixed into the panel's, a
// slight gradient, a bevel); a click recalls it as a band button would, the right button removes
// it. The same frequency again replaces its memory. Kept in the settings (QuickMemories).
// v360: the size of the quick memory buttons and of Quick Mem: 25 % smaller than 72 x 23 (the
// text 9 px instead of 12)
static const int QMEM_W = 62, QMEM_H = 19;   // v361: a little larger, "Quick Mem" fits

void MicronSDR::setupQuickMem()
{
    // v345: the column at the left of the panel (where the tab title "Memory" was - the tab bar
    // hidden, the panel has one tab only) holds Quick Mem and its buttons in one row from the top
    // down (scrolled when they are more than its height); the right part, the station memories
    QWidget *page = pMem->ui.tab;
    QVBoxLayout *pageL = pMem->ui.verticalLayout_2;
    pMem->ui.tabWidget->tabBar()->hide();
    // v350: the panel's own style sheet - the controls as everywhere (their frames: the closer sheet
    // of WdgMainGraph took them) and its frame and partition (styles/mempanel.qss)
    // v365: + its field, that of the frequency digits (styles/mempanelfield.qss: the panel's own only,
    // the splitter's sheet would give it to the panorama's side too)
    pMem->setStyleSheet(Theme::styleSheet(":/styles/controls.qss") + Theme::styleSheet(":/styles/mempanel.qss")
                        + Theme::styleSheet(":/styles/mempanelfield.qss"));
    Splitter->setStyleSheet(Theme::styleSheet(":/styles/mempanel.qss"));  // v351: its handle, a 1 px line
    // v376: the handle 1 px wide - the style sheet's width does not set it (the style's 4 px stayed:
    // with the handle in the frame colour since v371 a 4 px line between the scale and the panel)
    Splitter->setHandleWidth(1);
    // the station memories into a part of their own, as they were in the page
    QWidget *right = new QWidget(page);
    right->setObjectName("stationMemPart");
    QVBoxLayout *rightL = new QVBoxLayout(right);
    rightL->setSpacing(pageL->spacing());
    rightL->setContentsMargins(4, 4, 4, 4);   // v349: 4 px from the partition (and the frame)
    while(pageL->count() > 0)
    {
        const int st = pageL->stretch(0);
        QLayoutItem *it = pageL->takeAt(0);
        if(QWidget *w = it->widget())
        {
            rightL->addWidget(w, st);
            delete it;
        }
        else if(QLayout *l = it->layout())
        {
            l->setParent(nullptr);
            rightL->addLayout(l, st);
        }
        else
            rightL->addItem(it);
    }
    // v349: Add / Del and the comment row on the same left and right edges as the table
    for(QLayout *l : { (QLayout *)pMem->ui.horizontalLayout_12, (QLayout *)pMem->ui.horizontalLayout })
    {
        QMargins m = l->contentsMargins();
        m.setLeft(0);
        m.setRight(0);
        l->setContentsMargins(m);
    }
    // the column: Quick Mem, then the buttons (72 px wide, as AetherSDR's strip; v360: 25 % smaller,
    // 54 x 17, the column as narrow: the buttons and its 4 px margins)
    QWidget *col = new QWidget(page);
    col->setObjectName("quickMemColumn");
    col->setFixedWidth(QMEM_W + 4);         // v376: 2 px either side of the buttons (was 4)
    QVBoxLayout *colL = new QVBoxLayout(col);
    colL->setContentsMargins(2, 4, 2, 4);    // v349: 4 px from the partition; v376: 2 px at the sides
    colL->setSpacing(4);
    pbQuickMem = new QPushButton("Quick Mem", col);
    pbQuickMem->setObjectName("pbQuickMem");
    // v360: as the memory buttons; v379: 1 px less each way - their right and bottom frame line is
    // near-black (the bevel), so a memory button looks 1 px narrower and lower than its size
    pbQuickMem->setFixedSize(QMEM_W - 1, QMEM_H - 1);
    pbQuickMem->setFocusPolicy(Qt::NoFocus);
    pbQuickMem->setToolTip("Remember the current frequency with all its settings (mode, filter, AGC, NR / NB,\n"
                           "RF gain, ATT / LNA, step, volume, RIT / XIT, split, RX2, the view): a button below,\n"
                           "coloured by the band plan. Click a button to recall it, the right button to remove it.");
    connect(pbQuickMem, &QPushButton::clicked, this, [this]() { addQuickMem(); });
    QScrollArea *scroll = new QScrollArea(col);
    scroll->setObjectName("quickMemScroll");
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setWidgetResizable(true);
    quickBox = new QWidget;
    quickBox->setObjectName("quickMemBox");
    quickBox->setFixedHeight(0);
    quickBox->installEventFilter(new ResizeWatcher(quickBox, [this]() { layoutQuickMem(); }));
    scroll->setWidget(quickBox);
    colL->addWidget(pbQuickMem, 0, Qt::AlignLeft);      // v371 / v379: its left edge on theirs
    colL->addWidget(scroll, 1);
    // v349: a vertical partition between them, as thick as the frame (styles/micronsdr.qss:
    // #memPanelPartition): the quick memories and the station memories, two panels
    QWidget *part = new QWidget(page);
    part->setObjectName("memPanelPartition");
    part->setAttribute(Qt::WA_StyledBackground, true);
    part->setFixedWidth(1);
    QHBoxLayout *row = new QHBoxLayout;
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(0);
    row->addWidget(col);
    row->addWidget(part);
    row->addWidget(right, 1);
    pageL->setContentsMargins(0, 0, 0, 0);
    pageL->addLayout(row);
}

void MicronSDR::addQuickMem()
{
    const int f = pGraph->pGl->GetDDSFreq() + pGraph->pGl->GetFilter();   // the receiver's frequency
    if(f <= 0)
        return;
    TuneMem m;
    clearMem(m);
    captureMem(m, f);
    captureView(m);
    for(int i = 0; i < quickMem.size(); i++)
        if(quickMem[i].freq == f)
        {
            quickMem[i] = m;                // the same frequency: its memory renewed
            rebuildQuickMem();
            return;
        }
    quickMem.append(m);
    rebuildQuickMem();
    qInfo("MicronSDR: quick memory %d: %d Hz", (int)quickMem.size(), f);
}

void MicronSDR::recallQuickMem(int i)
{
    if(i < 0 || i >= quickMem.size())
        return;
    if(txFreqLocked() || ui->pbMox->isChecked())
        return;                             // no frequency change during the transmission
    if(rxFocus == 1)
        setRxFocus(0);                      // as the band buttons: RX1
    if(rx2Running)
        saveRx2Mem();
    saveMemories();                         // the live state into its zone's memory first
    const TuneMem m = quickMem[i];
    recallButton(m, m.freq);
    updateBandButtons();
}

void MicronSDR::rebuildQuickMem()
{
    if(!quickBox)
        return;
    for(QPushButton *b : quickBox->findChildren<QPushButton *>(QString(), Qt::FindDirectChildrenOnly))
        delete b;
    // the colours of AetherSDR's quick memory buttons: the band plan colour mixed into the
    // panel's (fill 48 % -> 34 % top to bottom, hover 58 % -> 44 %), a bevel (top / left a shade
    // lighter, bottom / right the colour at 20 % in near-black), light text
    const QColor base = Theme::qcolor("color.background.app");
    auto mixed = [&base](const QColor &c, double t) {
        return QColor::fromRgbF(float(c.redF()*t + base.redF()*(1.0 - t)), float(c.greenF()*t + base.greenF()*(1.0 - t)),
                                float(c.blueF()*t + base.blueF()*(1.0 - t)));
    };
    for(int i = 0; i < quickMem.size(); i++)
    {
        const TuneMem &m = quickMem[i];
        QPushButton *b = new QPushButton(QString::number(m.freq/1e6, 'f', 3), quickBox);
        b->setFocusPolicy(Qt::NoFocus);
        QString mode;
        if(QAbstractButton *mb = pModeBut->button(m.mode))
            mode = mb->text();
        b->setToolTip(QString("%1 MHz  %2").arg(m.freq/1e6, 0, 'f', 6).arg(mode)
                      + (m.zoom >= 1.0 ? QString("\nthe view as it was (zoom x%1)").arg(m.zoom, 0, 'f', 1) : QString())
                      + "\nClick: recall, right button: remove");
        const QColor c = Panarama::bandPlanColorAt(m.freq);
        const QColor top = mixed(c, 0.48), bottom = mixed(c, 0.34), light = top.lighter(112);
        const QColor dark = QColor::fromRgbF(float(c.redF()*0.2 + 0.0196*0.8), float(c.greenF()*0.2 + 0.0314*0.8),
                                             float(c.blueF()*0.2 + 0.0471*0.8));
        b->setStyleSheet(QString("QPushButton { background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %1, stop:1 %2); "
                                 "border: 1px solid; border-top-color: %3; border-left-color: %3; border-bottom-color: %4; "
                                 "border-right-color: %4; border-radius: 3px; color: #f0f0f0; font-size: 9px; font-weight: bold; "
                                 "padding: 0px; }"
                                 "QPushButton:hover { background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %5, stop:1 %6); }")
                         .arg(top.name(), bottom.name(), light.name(), dark.name(), mixed(c, 0.58).name(), mixed(c, 0.44).name()));
        connect(b, &QPushButton::clicked, this, [this, i]() { recallQuickMem(i); });
        b->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(b, &QPushButton::customContextMenuRequested, this, [this, b, i]() {
            QMenu menu;
            menu.setStyleSheet(Theme::styleSheet(":/styles/menu.qss"));
            QAction *rm = menu.addAction("Remove");
            QAction *all = menu.addAction("Remove all");
            QAction *got = menu.exec(b->mapToGlobal(QPoint(b->width(), 0)));
            if(got == rm && i < quickMem.size())
                quickMem.removeAt(i);
            else if(got == all)
                quickMem.clear();
            else
                return;
            QTimer::singleShot(0, this, [this]() { rebuildQuickMem(); });   // not inside its own button's event
        });
        b->show();
    }
    layoutQuickMem();
}

// The buttons in rows over their box's width (v345: one row, the column at the left), 3 px apart
void MicronSDR::layoutQuickMem()
{
    if(!quickBox)
        return;
    const QList<QPushButton *> bs = quickBox->findChildren<QPushButton *>(QString(), Qt::FindDirectChildrenOnly);
    const int gap = 3, h = QMEM_H, W = qMax(20, quickBox->width());     // v345: the column's width
    const int cols = qMax(1, (W + gap)/(QMEM_W + gap));
    const int bw = (W - (cols - 1)*gap)/cols;
    // v371: the buttons as wide as Quick Mem, centred in the column (they were as wide as the box,
    // from its left edge)
    const int x0 = cols == 1 ? qMax(0, (W - QMEM_W)/2) : 0;
    for(int i = 0; i < bs.size(); i++)
        bs[i]->setGeometry(x0 + (i % cols)*(bw + gap), (i / cols)*(h + gap), cols == 1 ? qMin(bw, QMEM_W) : bw, h);
    const int rows = (bs.size() + cols - 1)/cols;
    const int need = rows ? rows*(h + gap) - gap : 0;
    if(quickBox->height() != need)
        quickBox->setFixedHeight(need);
}

// Amateur band button: its band from the band plan ("button ham 160m 1800 2000"); -1 / -1 if
// none
void MicronSDR::hamBandRange(int band, int &lo, int &hi)
{
    lo = hi = -1;
    static const struct { int band; const char *name; } names[] = {
        { BAND160M, "160m" }, { BAND80M, "80m" }, { BAND60M, "60m" }, { BAND40M, "40m" }, { BAND30M, "30m" },
        { BAND20M, "20m" }, { BAND17M, "17m" }, { BAND15M, "15m" }, { BAND12M, "12m" }, { BAND10M, "10m" } };
        // no 6 m: the Micron-TRX receive / transmit path ends at 35 MHz (its button is hidden)
    for(const auto &n : names)
    {
        if(n.band != band)
            continue;
        for(const BandPlanButton &b : bandPlanButtons())
            if(b.zone == BZ_HAM && b.name.compare(QLatin1String(n.name), Qt::CaseInsensitive) == 0)
            {
                lo = (int)b.startHz;
                hi = (int)b.endHz;
                return;
            }
    }
}

// Band button of the amateur band (band plan buttons) that contains freq, -1 = none
int MicronSDR::hamBandOf(int freq)
{
    for(int b = BAND160M; b <= HAM_LAST_BAND; b++)
    {
        int lo, hi;
        hamBandRange(b, lo, hi);
        if(hi > 0 && freq >= lo && freq <= hi)
            return b;
    }
    return -1;
}

// A band button (or its key / panel / S-meter equivalent): see "Tuning memories"
void MicronSDR::OnChangeBand(int Mode)
{
    if(txFreqLocked())
        return;                         // no frequency change during the transmission
    if(ui->pbMox->isChecked())
        return;
    if(rxFocus == 1)
        setRxFocus(0);          // band buttons work on RX1
    if(rx2Running)
        saveRx2Mem();
    saveMemories();
    int lo, hi;
    if(swlOn && swlIndexOfId(Mode) >= 0)
    {
        // SWL: the buttons are the broadcast bands; default the middle of the band
        int i = swlIndexOfId(Mode);
        swlRange(i, lo, hi);
        int f = swlMem[i].freq;
        if(f < lo || f > hi)
            f = ((lo + hi)/2 + 500)/1000*1000;
        recallButton(swlMem[i], f);
    }
    else if(Mode == BANDGEN)
    {
        // GEN: its frequency must be outside the amateur and broadcast bands (an old / default
        // memory may be there) - else 10 MHz
        int f = btnMem[BANDGEN].freq;
        if(f == 0 || zoneOf(f) != BANDGEN)
            f = 10000000;
        recallButton(btnMem[BANDGEN], f);
    }
    else if(Mode >= BAND160M && Mode <= HAM_LAST_BAND)
    {
        hamBandRange(Mode, lo, hi);
        int f = btnMem[Mode].freq;
        if(hi > 0 && (f < lo || f > hi))
            f = ((lo + hi)/2 + 500)/1000*1000;  // outside its band (old memory): the middle
        recallButton(btnMem[Mode], f);
    }
    else
    {
        carryFilters(CurrentBandIndex, Mode);
        selectBand(Mode, BAND_LIVE);        // 2 m / 70 cm (not in the band plan)
    }
    updateBandButtons();
    rx2FollowBand();
}

// RX1 changed the band with a button: RX2 goes to its memory of the new amateur band (or to
// the RX1 frequency) with the settings of RX1; outside the amateur bands RX2 is switched off
void MicronSDR::rx2FollowBand()
{
    int f1 = pGraph->pGl->GetDDSFreq() + pGraph->pGl->GetFilter();
    int b = hamBandOf(f1);
    if(!rx2Running)
    {
        // RX2 off: its frequency and settings are prepared the same way, so that it starts
        // with them when it is switched on
        if(b < 0)
            return;
        int lo, hi;
        hamBandRange(b, lo, hi);
        int f2 = rx2Mem[b];
        if(f2 < lo || f2 > hi)
            f2 = f1;
        disconnect(pVfoB, SIGNAL(valueChanged(int)), this, SLOT(OnVfoBChanged(int)));
        pVfoB->setValue(f2);
        connect(pVfoB, SIGNAL(valueChanged(int)), this, SLOT(OnVfoBChanged(int)));
        rx2Band = b;
        rx2BandKey = rx2Key(f2);
        captureMem(rxLive[1], f1);      // the settings of RX1 in the new band
        rx2LiveValid = true;
        rx2LiveBand = b;
        return;
    }
    if(b < 0)
    {
        OnRx2(false);
        return;
    }
    int lo, hi;
    hamBandRange(b, lo, hi);
    int f2 = rx2Mem[b];
    if(f2 < lo || f2 > hi)
        f2 = f1;
    rx2BandKey = rx2Key(f2);            // no second take from the VFO B change below
    rx2Band = b;
    rx2LiveBand = b;
    rx2LiveValid = true;
    disconnect(pVfoB, SIGNAL(valueChanged(int)), this, SLOT(OnVfoBChanged(int)));
    pVfoB->setValue(f2);
    connect(pVfoB, SIGNAL(valueChanged(int)), this, SLOT(OnVfoBChanged(int)));
    pGraph->pGl->SetFilter2(f2 - pGraph->pGl->GetDDSFreq());
    rx2TakeRx1Params();
    retuneRx2();
}

// ---- SWL mode: the 10 band buttons (160 .. 10 m) become the broadcast band buttons
// MW, 120M, 90M, 61M, 49M, 41M, 31M, 25M, 22M, 19M (and 4 more). Their names and bands: the
// "button bc" lines of the band plan in their order; one not there: the built-in one.
static const char *SWL_LABELS[14] = { "MW", "120M", "90M", "61M", "49M", "41M", "31M", "25M", "22M", "19M",
                                      "16M", "15M", "13M", "11M" };

// the i-th broadcast button of the band plan, 0 if none
static const BandPlanButton *swlButton(int i)
{
    int k = 0;
    for(const BandPlanButton &b : bandPlanButtons())
        if(b.zone == BZ_BC && k++ == i)
            return &b;
    return 0;
}

static QString swlLabel(int i)
{
    const BandPlanButton *b = swlButton(i);
    return b ? b->name : QString(SWL_LABELS[qBound(0, i, 13)]);
}

// SWL button index <-> band button id: 0..9 the shared buttons 160 .. 10 m, 10..13 the extra ones
int MicronSDR::swlButtonId(int i)
{
    return (i < SWL_HF) ? BAND160M + i : SWL_EXTRA_ID + (i - SWL_HF);
}

int MicronSDR::swlIndexOfId(int id)
{
    if(id >= BAND160M && id < BAND160M + SWL_HF)
        return id - BAND160M;
    if(id >= SWL_EXTRA_ID && id < SWL_EXTRA_ID + SWL_BANDS - SWL_HF)
        return SWL_HF + id - SWL_EXTRA_ID;
    return -1;
}

void MicronSDR::swlRange(int i, int &lo, int &hi)
{
    // the band plan button
    if(const BandPlanButton *bb = swlButton(i))
    {
        lo = (int)bb->startHz;
        hi = (int)bb->endHz;
        return;
    }
    // none: the built-in one - windows to look in: the broadcast segments of the band plan only
    static const int win[14][2] = {
        { 100000, 1800000 }, { 2300000, 2500000 }, { 3200000, 3400000 }, { 4750000, 5060000 },
        { 5900000, 6200000 }, { 7300000, 7450000 }, { 9400000, 9900000 }, { 11600000, 12100000 },
        { 13570000, 13870000 }, { 15100000, 15800000 }, { 17480000, 17900000 },
        { 18900000, 19020000 }, { 21450000, 21850000 }, { 25670000, 26100000 } };
    static int rlo[14], rhi[14];
    static bool ready = false;
    if(!ready)
    {
        for(int k = 0; k < 14; k++)
        {
            const int type = BP_BC;
            double a = 1e12, b = -1.0;
            const QVector<BandPlanItem> &bp = bandPlan();
            for(int e = 0; e < bp.size(); e++)
            {
                const BandPlanItem &p = bp[e];
                if(p.zone != BZ_BC || p.type != type || p.endHz < win[k][0] || p.startHz > win[k][1])
                    continue;
                a = qMin(a, p.startHz);
                b = qMax(b, p.endHz);
            }
            if(b < 0)
            {
                a = win[k][0];
                b = win[k][1];
            }
            rlo[k] = (int)a;
            rhi[k] = (int)b;
        }
        ready = true;
    }
    lo = rlo[qBound(0, i, 13)];
    hi = rhi[qBound(0, i, 13)];
}

// SWL button whose broadcast band contains freq (|f|), -1 = none
int MicronSDR::swlBandOf(int freq)
{
    int f = qAbs(freq);
    for(int i = 0; i < SWL_BANDS; i++)
    {
        int lo, hi;
        swlRange(i, lo, hi);
        if(f >= lo && f <= hi)
            return i;
    }
    return -1;
}

// HF / SWL switch (a click): the band buttons show the broadcast band names in yellow in SWL
// mode. The SWL button itself is lit on a broadcast frequency (updateBandButtons)
void MicronSDR::setSwlMode(bool on)
{
    swlOn = on;
    for(int i = 0; i < SWL_HF; i++)
    {
        QAbstractButton *b = pBandBut->button(BAND160M + i);
        b->setText(on ? swlLabel(i) : hfBandText[i]);
        b->setStyleSheet(on ? Theme::resolve("QPushButton { color: {{color.signal.label.yellow}}; }") : "");
    }
    for(int i = SWL_HF; i < SWL_BANDS; i++)     // the extra SWL buttons: SWL mode only
    {
        QPushButton *b = pbSwlExtra[i - SWL_HF];
        b->setText(swlLabel(i));
        b->setVisible(on);
    }
    updateBandButtons();
}

// The lit band button: HF - the band of the receiver; SWL - the broadcast band of the receiver,
// GEN in the other frequencies, none on an amateur band
void MicronSDR::updateBandButtons()
{
    if(!pBandBut || !pGraph)
        return;
    // by the receiver frequency (band plan): at most one of SWL (broadcast group) and GEN (the
    // other frequencies) is lit; SWL mode: the broadcast band of an SWL button -> that button;
    // HF: amateur band -> its button
    int f = pGraph->pGl->GetDDSFreq() + pGraph->pGl->GetFilter();
    int g = freqGroupOf(f);
    // the layout follows the frequency group when the receiver ENTERS a group (whatever retuned
    // it): amateur -> HF buttons, broadcast -> SWL buttons, other -> as it is. A click on SWL
    // still switches the layout by hand until the next change of the group.
    if(g != layoutGroup)
    {
        layoutGroup = g;
        if(g == 0 && swlOn)
        {
            setSwlMode(false);              // calls updateBandButtons again (group unchanged)
            return;
        }
        if(g == 1 && !swlOn)
        {
            setSwlMode(true);
            return;
        }
    }
    int target = -1;
    int sb = swlOn ? swlBandOf(f) : -1;
    if(sb >= 0)
        target = swlButtonId(sb);           // SWL mode: its broadcast band button
    else if(g == 2)
        target = BANDGEN;
    else if(!swlOn)
    {
        int hb = hamBandOf(f);
        if(hb >= 0)
            target = hb;
    }
    if(pbSwl)
        pbSwl->setChecked(g == 1);          // lit on a broadcast frequency
    if(target >= 0 && pBandBut->button(target))
    {
        if(!pBandBut->button(target)->isChecked())
            pBandBut->button(target)->setChecked(true);
    }
    else if(pBandBut->checkedButton())
    {
        pBandBut->setExclusive(false);
        pBandBut->checkedButton()->setChecked(false);
        pBandBut->setExclusive(true);
    }
}

// Switch the band index. BAND_LIVE: tune to OptBands[band].MainFreq with its CurrentModeIndex
// (start, restart, recallButton); BAND_CROSS: the receiver went into it by tuning - no retuning,
// the live state (mode, filters) carried over (the zone memory may change it afterwards,
// applyBandZone)
void MicronSDR::selectBand(int Mode, int how)
{
    if(ui->pbMox->isChecked())
        return;
    qDebug() << "MicronSDR: selectBand(" << Mode << "," << how << ") band mode" << OptBands[Mode].CurrentModeIndex
             << "freq" << OptBands[Mode].MainFreq << "zone" << curZone;
    if(how == BAND_CROSS)
        carryFilters(CurrentBandIndex, Mode);
    // BAND_LIVE: the band's own frequency, mode and per-mode settings (filters) are kept as they
    // are now and applied below; nothing during the tuning may change them (bandLiveBusy)
    const bool live = (how != BAND_CROSS);
    const bool busyBefore = bandLiveBusy;
    const int liveFreq = OptBands[Mode].MainFreq;
    const int liveMode = OptBands[Mode].CurrentModeIndex;
    OPT_MODE liveModes[NUM_MODES];
    for(int k = 0; k < NUM_MODES; k++)
        liveModes[k] = OptBands[Mode].Mode[k];
    if(live)
        bandLiveBusy = true;
    BandModeChecked = Mode;
    CurrentBandIndex = Mode;
    // the memory zone of the new frequency first: the tuning below must not switch zones
    if(how != BAND_CROSS)
    {
        curZone = zoneOf(OptBands[CurrentBandIndex].MainFreq);
        zoneLastFreq = OptBands[CurrentBandIndex].MainFreq;
    }
    pGraph->pGl->SetBand(CurrentBandIndex);
    if(CurrentBandIndex > BAND07M)
    {
        if(!txAnywhere())
        {
            ui->pbMox->setEnabled(false);
            ui->pbTone->setEnabled(false);
        }
    }
    else
    {
        if(!pMem->isPlay())
        {
            ui->pbMox->setEnabled(true);
            ui->pbTone->setEnabled(true);
        }
    }
    OnVolume(OptBands[CurrentBandIndex].Volume);
    OnAgc(OptBands[CurrentBandIndex].RfGain);
    updateTxLevel();                        // power correction of the new band
    // ExControl(CurrentBandIndex, (TRXMODE)TxMode);   // no external control on Micron
    pBandBut->button(Mode)->setChecked(true);
    pSM->SetBand(Mode);
    if(Mode == BAND2M)
    {
        SetFreqMin(BPF2_START);
        SetFreqMax(BPF2_END);
        SetFreq(OptBands[CurrentBandIndex].MainFreq);
        pGraph->pGl->SetDDSFreq(OptBands[CurrentBandIndex].MainFreq - FilterPosFreq);
        pSdrCtrl->SetDdsFreq(OptBands[CurrentBandIndex].MainFreq - FilterPosFreq);
        pSmeter->SetVHF(true);
        onXvAntSwitch(0);
    }
    else if(Mode == BAND07M)
    {
        SetFreqMin(BPF07_START);
        SetFreqMax(BPF07_END);
        SetFreq(OptBands[CurrentBandIndex].MainFreq);
        pGraph->pGl->SetDDSFreq(OptBands[CurrentBandIndex].MainFreq - FilterPosFreq);
        pSdrCtrl->SetDdsFreq(OptBands[CurrentBandIndex].MainFreq - FilterPosFreq);
        pSmeter->SetVHF(true);
        onXvAntSwitch(0);
    }
    else
    {
        SetFreqMin(-35000000);      // Micron-TRX receivers: -35 .. 35 MHz (below 0 mirrored)
        SetFreqMax(35000000);
        if(how != BAND_CROSS)
        {
            SetFreq(OptBands[CurrentBandIndex].MainFreq);
            pGraph->pGl->SetDDSFreq(OptBands[CurrentBandIndex].MainFreq - FilterPosFreq);
            pSdrCtrl->SetDdsFreq(OptBands[CurrentBandIndex].MainFreq - FilterPosFreq);
        }
        pSmeter->SetVHF(false);
    }
    // the mode (with its filter and Step). Crossing: the current one. Live: the band's; the
    // frequency group of the new frequency is set first (no group memory loaded over it).
    {
        int m;
        if(how == BAND_CROSS)
            m = pModeBut->checkedId();
        else
        {
            CurrentBandIndex = Mode;
            OptBands[Mode].MainFreq = liveFreq;
            OptBands[Mode].CurrentModeIndex = liveMode;
            for(int k = 0; k < NUM_MODES; k++)
                OptBands[Mode].Mode[k] = liveModes[k];
            curZone = zoneOf(OptBands[CurrentBandIndex].MainFreq);
            zoneLastFreq = OptBands[CurrentBandIndex].MainFreq;
            m = OptBands[CurrentBandIndex].CurrentModeIndex;
        }
        if(m < 0 || m == DRM || !pModeBut->button(m))     // DRM, DSB removed
            m = AM;
        pModeBut->button(m)->setChecked(true);
        OnChangeMode(m);
    }
    pGraph->pGl->SetFilter2(-pGraph->pGl->GetDDSFreq() + pVfoB->value());
    OnChangeFilter(OptBands[CurrentBandIndex].Mode[OptBands[CurrentBandIndex].CurrentModeIndex].FilterIndex);
    // the band buttons by the receiver frequency (a broadcast frequency is in the band index
    // GEN: without this GEN was lit too, e.g. at the start on an SWL frequency)
    if(how != BAND_CROSS)
        updateBandButtons();
    if(live)
        bandLiveBusy = busyBefore;
}

// a mode button pressed: in FT mode it ends FT (the receiver back), then this mode
// CW reverse (the menu of the CW button): the CW button becomes CWL / CWU; in CW now: at once
void MicronSDR::setCwReverse(bool on)
{
    cwReverse = on;
    {
        QSettings st(QDir::homePath() + "/MicronSDR/Options.ini", QSettings::IniFormat);
        st.setValue("OptionsWindow/CwReverse", on);
    }
    ui->pbCWU->setVisible(!on);
    ui->pbCWL->setVisible(on);
    const int m = pModeBut->checkedId();
    if(m == CWL || m == CWU)
        pModeBut->button(on ? CWL : CWU)->click();
}

void MicronSDR::OnModeButton(int Mode)
{
    const int old = ftOn ? -1 : slotNow();      // the mode memory of the slot left
    if(old >= 0)
        slotSave(old);
    rtdOff(false);                      // a mode by hand: RTD off, the mode the one clicked
    if(ftOn)
    {
        ftExitMode = Mode;
        ftExit();
        ftExitMode = -1;
        return;
    }
    OnChangeMode(Mode);
    const int now = slotNow();
    if(old >= 0 && now != old)
        slotLoad(now);                  // the memory of the slot entered (if it has one here)
}

// ---- mode memories inside a zone (see the header) ----------------------------------------------

int MicronSDR::slotOfMode(int mode)
{
    switch(mode)
    {
        case CWL: case CWU: return SLOT_CW;
        case FDV:           return SLOT_FDV;
        default:            return SLOT_COMMON;
    }
}

int MicronSDR::slotNow() const
{
    if(pbRTD && pbRTD->isChecked())
        return SLOT_RTD;
    return slotOfMode(pModeBut->checkedId());
}

void MicronSDR::slotSave(int slot)
{
    if(ftOn || TrxMode == TX || slot < 0 || slot >= SLOTS)
        return;
    const int f = pGraph->pGl->GetDDSFreq() + pGraph->pGl->GetFilter();
    SlotMem m;
    m.freq = f;
    m.filt = pGraph->pGl->GetFilter();
    m.zoom = pGraph->pGl->GetScaleGrid();
    m.zpos = pGraph->pGl->zoomPos();
    slotMem[zoneOf(f) * SLOTS + slot] = m;
}

// the frequency, the receiver's place on the panorama and the zoom of the slot in this zone;
// false: none saved here yet (left as it is)
bool MicronSDR::slotLoad(int slot)
{
    if(ftOn || TrxMode == TX || txFreqLocked() || slot < 0 || slot >= SLOTS)
        return false;
    const int f = pGraph->pGl->GetDDSFreq() + pGraph->pGl->GetFilter();
    const int zone = zoneOf(f);
    auto it = slotMem.constFind(zone * SLOTS + slot);
    if(it == slotMem.constEnd() || it->freq == 0 || zoneOf(it->freq) != zone)
        return false;
    if(it->zoom >= 1.0)
        pGraph->pGl->setViewState(it->zoom, it->zpos);
    FilterPosFreq = it->filt;
    pGraph->pGl->SetFilter(it->filt);
    OnChangeStationFreq(it->freq);
    qDebug() << "MicronSDR: mode memory" << slot << "of zone" << zone << ":" << it->freq << "Hz";
    return true;
}

void MicronSDR::OnChangeMode(int Mode)
{
    if(Mode == DRM || !pModeBut->button(Mode))     // DRM, DSB removed (no button): AM instead
        Mode = AM;
    if(Mode == CWL || Mode == CWU)
        Mode = cwReverse ? CWL : CWU;   // one CW (band memories, CAT, TCI): its reverse setting
    else if(pbCWD && pbCWD->isChecked())
        pbCWD->setChecked(false);       // the CW decoder: in CW only (its panel closes)
    pModeBut->button(Mode)->setChecked(true);
    sdrMode = (SDRMODE)Mode;
    cwButtonsUi();
    if(pRtdPanel)
        pRtdPanel->setSideband(!(Mode == LSB || Mode == CWL || Mode == DIGL));  // RTTY: mark and space
    qDebug() << "MicronSDR: OnChangeMode(" << Mode << ") band" << CurrentBandIndex
             << "sender" << (sender() ? sender()->metaObject()->className() : "-");
    if((Mode == CWL) || (Mode == CWU) || (Mode == DIGL) || (Mode == DIGU) || (Mode == FDV) || (pOpt->ui.chbVacEnable->isChecked()))
    {
        pVoiceRec->Stop();
        ui->pbVoicePlay->setEnabled(false);
        ui->pbVoiceRec->setEnabled(false);
    }
    else
    {
        ui->pbVoicePlay->setEnabled(true);
        ui->pbVoiceRec->setEnabled(true);
    }
    SetTxFilter();              // by the mode of the transmitting receiver (txModeNow)
    pGraph->pGl->SetMode((SDRMODE)Mode);
    if(Mode == CWL || Mode == CWU)
    {
        ui->swMicSpeed->setCurrentIndex(1);
        ui->swMicSpeed->hide();             // CW: no Mic / Speed slider, the others take the place
        ui->StWdg0->setCurrentIndex(1);
        ui->pbF0->setText("25");
        ui->pbF1->setText("50");
        ui->pbF2->setText("100");
        ui->pbF3->setText("200");
        ui->pbF4->setText("300");
        ui->pbF5->setText("500");
        ui->pbF6->setText("750");
        ui->pbF7->setText("1000");
    }
    else
    {
        ui->swMicSpeed->setCurrentIndex(0);
        ui->swMicSpeed->show();
        ui->StWdg0->setCurrentIndex(0);
        if(Mode == LSB || Mode == USB || Mode == FDV)
        {
            ui->pbF0->setText("1.8K");
            ui->pbF1->setText("2.0K");
            ui->pbF2->setText("2.4K");
            ui->pbF3->setText("2.7K");
            ui->pbF4->setText("3.0K");
            ui->pbF5->setText("3.3K");
            ui->pbF6->setText("3.9K");
            ui->pbF7->setText("4.5K");
        }
        else if(Mode == DIGL || Mode == DIGU )
        {
            ui->pbF0->setText("1.8K");
            ui->pbF1->setText("2.0K");
            ui->pbF2->setText("2.4K");
            ui->pbF3->setText("2.7K");
            ui->pbF4->setText("3.0K");
            ui->pbF5->setText("3.3K");
            ui->pbF6->setText("3.9K");
            ui->pbF7->setText("4.5K");
        }
        else if(Mode == AM || Mode == SAM || Mode == DSB || Mode == FMN)
        {
            ui->pbF0->setText("2.5K");
            ui->pbF1->setText("3.0K");
            ui->pbF2->setText("3.3K");
            ui->pbF3->setText("4.0K");
            ui->pbF4->setText("5.0K");
            ui->pbF5->setText("6.5K");
            ui->pbF6->setText("8.0K");
            ui->pbF7->setText("10.0K");
        }
        else
        {
            ui->pbF0->setText(" ");
            ui->pbF1->setText(" ");
            ui->pbF2->setText(" ");
            ui->pbF3->setText(" ");
            ui->pbF4->setText(" ");
            ui->pbF5->setText(" ");
            ui->pbF6->setText(" ");
            ui->pbF7->setText(" ");
        }
    }
    if(Mode == DRM)
    {
        ui->pbF0->setEnabled(false);
        ui->pbF1->setEnabled(false);
        ui->pbF2->setEnabled(false);
        ui->pbF3->setEnabled(false);
        ui->pbF4->setEnabled(false);
        ui->pbF5->setEnabled(false);
        ui->pbF6->setEnabled(false);
        ui->pbF7->setEnabled(false);
        ui->pbF8->setEnabled(false);
    }
    else
    {
        ui->pbF0->setEnabled(true);
        ui->pbF1->setEnabled(true);
        ui->pbF2->setEnabled(true);
        ui->pbF3->setEnabled(true);
        ui->pbF4->setEnabled(true);
        ui->pbF5->setEnabled(true);
        ui->pbF6->setEnabled(true);
        ui->pbF7->setEnabled(true);
        ui->pbF8->setEnabled(true);
    }
    if(ui->pbMox->isChecked())
        SetTxFilter();
    pModeBut->button(Mode)->setChecked(true);
    pSM->SetMod(Mode);
    OptBands[CurrentBandIndex].CurrentModeIndex = Mode;
    if(modeGroupOf(Mode) != agcGrpNow)
        loadAgcGroup(modeGroupOf(Mode));    // Options -> DSP -> AGC of this mode group
    pMenuAgc->actions().at(OptBands[CurrentBandIndex].Mode[Mode].cbAgcIndex)->setChecked(true);
    OnAgcChanged(pMenuAgc->actions().at(OptBands[CurrentBandIndex].Mode[Mode].cbAgcIndex));
    dspRx()->SetMode((SDRMODE)Mode);
    ui->pbNr->setChecked(OptBands[CurrentBandIndex].Mode[Mode].NrEnable);
    ui->pbAnf->setChecked(OptBands[CurrentBandIndex].Mode[Mode].AnfEnable);
    ui->pbNb->setChecked(OptBands[CurrentBandIndex].Mode[Mode].Nb1Enable);
    ui->pbNb2->setChecked(OptBands[CurrentBandIndex].Mode[Mode].Nb2Enable);
    ui->pbBin->setChecked(OptBands[CurrentBandIndex].Mode[Mode].BinEnable);
    OnNr(OptBands[CurrentBandIndex].Mode[Mode].NrEnable);
    OnAnf(OptBands[CurrentBandIndex].Mode[Mode].AnfEnable);
    OnNb(OptBands[CurrentBandIndex].Mode[Mode].Nb1Enable);
    OnNb2(OptBands[CurrentBandIndex].Mode[Mode].Nb2Enable);
    OnBin(OptBands[CurrentBandIndex].Mode[Mode].BinEnable);
    ui->pbSql->setChecked(OptBands[CurrentBandIndex].Mode[Mode].SqlEnable);
    OnSql(ui->pbSql->isChecked());
    ui->pbGate->setChecked(OptBands[CurrentBandIndex].Mode[Mode].GateEnable);
    ui->pbComp->setChecked(OptBands[CurrentBandIndex].Mode[Mode].CompEnable);
    ui->pbCpdr->setChecked(OptBands[CurrentBandIndex].Mode[Mode].CpdrEnable);
    ui->slSql->setValue(OptBands[CurrentBandIndex].Mode[Mode].SqlValue);
    ui->slGate->setValue(OptBands[CurrentBandIndex].Mode[Mode].GateValue);
    ui->slComp->setValue(OptBands[CurrentBandIndex].Mode[Mode].CompValue);
    ui->slCpdr->setValue(OptBands[CurrentBandIndex].Mode[Mode].CpdrValue);
    if(Mode == DIGL)
        OnPitch(pOpt->ui.sbDigL->value());
    else if(Mode == DIGU)
        OnPitch(pOpt->ui.sbDigU->value());
    else
        OnPitch(OptBands[CurrentBandIndex].Pitch);
    int CurrMode, CurrFilterIdx;
    CurrMode = OptBands[CurrentBandIndex].CurrentModeIndex;
    CurrFilterIdx = OptBands[CurrentBandIndex].Mode[OptBands[CurrentBandIndex].CurrentModeIndex].FilterIndex;
    OnChangeTxPhaseRej(0);
    OnChangeTxGainRej(0);
    ui->sbVarHighFreq->setValue(OptBands[CurrentBandIndex].Mode[CurrMode].VarFilterH);
    ui->sbVarLowFreq->setValue(OptBands[CurrentBandIndex].Mode[CurrMode].VarFilterL);
    SetFreq(pGraph->pGl->GetDDSFreq() + pGraph->pGl->GetFilter());
    OnChangeFilter(OptBands[CurrentBandIndex].Mode[Mode].FilterIndex);
    emit ModeChanged(Mode);
    applyLiveStep();                        // the live Step of this mode group
    // FreeDV: the filter is the band of its mode, the filter buttons are locked; the speech
    // processing of the transmitter is off (DspUnit) - its controls too
    for(QAbstractButton *b : pFiltBut->buttons())
        b->setEnabled(Mode != FDV);
    fdvControls(Mode == FDV);
    fdvUpdate();                            // FreeDV receiver on / off
}

// ---- FreeDV ------------------------------------------------------------------------------------

// The band of the FreeDV mode now: centred at 1500 Hz, its RF bandwidth + margin on each side
void MicronSDR::fdvBand(int *lo, int *hi, int margin)
{
    static const int bw[FdvUnit::MODES] = { 1500, 1250, 1000, 1500 };     // RADE, 1600, 700D, 700E
    const int half = bw[qBound(0, pFdv->mode(), FdvUnit::MODES - 1)] / 2 + margin;
    *lo = 1500 - half;
    *hi = 1500 + half;
}

// The TX filter of the FreeDV mode now (the DSP filter and the TX shade), RADE, 1600, 700D, 700E.
// v403: as AetherSDR (fork builds 405 / 412 / 421, core/fdv/FdvState.h fdvTxBandHz): the band of
// the signal by the modems' own figures, cutting off what is not the signal (was the whole modem
// output with its skirts: RADE 100 .. 3000, 1600 700 .. 2300, 700D 600 .. 2400, 700E 400 .. 2600):
//   RADE  600 .. 2350: its 30 carriers 750 .. 2200 Hz (rade_ofdm.c), its own TX band-pass
//         (rade_tx.c, 1.2 x the span about 1475 Hz: 605 .. 2345 Hz)
//   1600  800 .. 2200: 16 carriers + pilot 75 Hz apart, 900 .. 2100, root raised cosine
//         alpha 0.5 at 50 baud (fdmdv.c): 862.5 .. 2137.5 Hz, the filter flat over it
//   700D  850 .. 2150: codec2's own TX band-pass filtP650S900 (ofdm.c allocate_tx_bpf)
//   700E  600 .. 2400: its TX band-pass filtP900S1100
// The receive band (fdvBand) is AetherSDR's already: the RF bandwidth + 100 Hz each side.
void MicronSDR::fdvTxBand(int *lo, int *hi)
{
    static const int band[FdvUnit::MODES][2] = { { 600, 2350 }, { 800, 2200 }, { 850, 2150 }, { 600, 2400 } };
    const int m = qBound(0, pFdv->mode(), FdvUnit::MODES - 1);
    *lo = band[m][0];
    *hi = band[m][1];
}

// ---- RTTY decoder: the receiver filter -----------------------------------------------------------------

// RTD on (or its centre / filter width changed): DIGU, the variable filter around the RTTY centre
// (one signal in it: the AGC not pulled by the others); width 0: the receiver not touched
void MicronSDR::rtdFilter(int centreHz, int widthHz)
{
    if(widthHz <= 0)
    {
        rtdRestore();
        return;
    }
    if(ftOn || TrxMode == TX)
        return;                         // FT has the receiver; not while transmitting
    if(!rtdManaged || rtdSavedBand != CurrentBandIndex)
    {
        if(rtdManaged)
            rtdRestore();               // another band: the old one back first
        rtdManaged = true;
        rtdSavedBand = CurrentBandIndex;
        rtdSavedMode = pModeBut->checkedId();
        rtdSavedDiguFilter = OptBands[CurrentBandIndex].Mode[DIGU].FilterIndex;
        rtdSavedL = OptBands[CurrentBandIndex].Mode[DIGU].VarFilterL;
        rtdSavedH = OptBands[CurrentBandIndex].Mode[DIGU].VarFilterH;
    }
    if(pModeBut->checkedId() != DIGU)
        OnChangeMode(DIGU);
    const int lo = qMax(50, centreHz - widthHz / 2), hi = qMin(4500, centreHz + widthHz / 2);
    OptBands[CurrentBandIndex].Mode[DIGU].VarFilterL = lo;
    OptBands[CurrentBandIndex].Mode[DIGU].VarFilterH = hi;
    OnChangeFilter(FILTER8);
    qDebug() << "RTTY: DIGU, filter" << lo << ".." << hi << "Hz";
}

// CWO (the keyer options) and CWM (the CW messages): in CW only - otherwise dimmed, CWM off
void MicronSDR::cwButtonsUi()
{
    const int m = pModeBut->checkedId();
    const bool cw = (m == CWL || m == CWU);
    if(pbCWM)
    {
        if(!cw && pbCWM->isChecked())
            pbCWM->setChecked(false);   // -> its panel closed, a message stopped
        pbCWM->setEnabled(cw);
    }
    if(pbCWO)
        pbCWO->setEnabled(cw);
}

// RTD off by another button: restoreMode false - a mode button was clicked (that mode follows)
void MicronSDR::rtdOff(bool restoreMode)
{
    if(!pbRTD || !pbRTD->isChecked())
        return;
    rtdKeepMode = !restoreMode;
    rtdByCode = true;                   // the caller keeps the mode memories
    pbRTD->setChecked(false);           // -> toggled: rtdRestore(restoreMode)
    rtdByCode = false;
    rtdKeepMode = false;
}

// RTD off: the filter of DIGU as before, the mode as before (if it is still DIGU)
void MicronSDR::rtdRestore(bool restoreMode)
{
    if(!rtdManaged)
        return;
    rtdManaged = false;
    const int b = rtdSavedBand;
    OptBands[b].Mode[DIGU].FilterIndex = rtdSavedDiguFilter;
    OptBands[b].Mode[DIGU].VarFilterL = rtdSavedL;
    OptBands[b].Mode[DIGU].VarFilterH = rtdSavedH;
    if(!restoreMode || ftOn || TrxMode == TX || b != CurrentBandIndex || pModeBut->checkedId() != DIGU)
        return;                         // the user went elsewhere meanwhile: left as it is
    if(rtdSavedMode != DIGU && pModeBut->button(rtdSavedMode))
        OnChangeMode(rtdSavedMode);
    else
        OnChangeFilter(rtdSavedDiguFilter);
    qDebug() << "RTTY: the receiver back, mode" << rtdSavedMode;
}

// ---- FT8 / FT4 / WSPR / JS8 receiving ----------------------------------------------------------------

// FT on: the receiver in DIGU with the 4.5 kHz filter, the tuning only from the decoder window
// (FTX / JS8: each a window of its own)
QWidget *MicronSDR::ftPanel() const
{
    return ftJs8 ? (QWidget *)pJs8Panel : (QWidget *)pFtPanel;
}

// the decoder window of ftJs8 shown: each a window of its own (MicronSDR FTX Decoder /
// MicronSDR JS8 Decoder); the main window stays as it is
void MicronSDR::ftShowPanel()
{
    if(ftJs8)
        pJs8Panel->showWindow(geometry());
    else
        pFtPanel->showWindow(geometry());
}

void MicronSDR::ftHidePanel()
{
    if(ftJs8)
        pJs8Panel->hideWindow();
    else
        pFtPanel->hideWindow();
}

void MicronSDR::ftPanelStart()
{
    if(ftJs8)
        pJs8Panel->start();             // -> tuneRequest -> ftTune
    else
        pFtPanel->start();
}

void MicronSDR::ftPanelStop()
{
    if(ftJs8)
        pJs8Panel->stop();
    else
        pFtPanel->stop();
}

void MicronSDR::ftEnter(int mode)
{
    const bool js8 = (mode == FT_JS8);
    if(ftOn)
    {
        if(js8 == ftJs8)
        {
            if(!js8)
                pFtPanel->setMode(mode);
            ftModeUi(js8 ? (int)FT_JS8 : pFtPanel->mode());
            return;
        }
        // the other window (FT <-> JS8): the receiver stays as in FT
        if(js8 ? !pFt->loadJs8() : !pFt->load())
        {
            QMessageBox::warning(this, js8 ? "JS8" : "FT8 / FT4 / WSPR", (js8 ? pFt->errorJs8() : pFt->error()) +
                                 (js8 ? "\n\nlibjs8.dll (JS8_src, built with MSYS2) must be next to the program."
                                      : "\n\nlibftx.dll (FT_src, built with MSYS2) must be next to the program."));
            ftModeUi(ftJs8 ? (int)FT_JS8 : pFtPanel->mode());
            return;
        }
        ftPanelStop();
        ftHidePanel();
        ftJs8 = js8;
        ftShowPanel();
        if(!js8)
            pFtPanel->setMode(mode);
        ftModeUi(js8 ? (int)FT_JS8 : pFtPanel->mode());
        ftPanelStart();
        QSettings ws(QDir::homePath() + "/MicronSDR/Options.ini", QSettings::IniFormat);
        ws.setValue("FT/LastWindow", js8 ? 1 : 0);
        qDebug() << "FT: window" << (js8 ? "JS8" : FtUnit::modeName(pFtPanel->mode()));
        return;
    }
    if(TrxMode == TX || !ui->pbStart->isChecked() || (js8 ? !pFt->loadJs8() : !pFt->load()))
    {
        ftButtonsUi();
        const QString e = js8 ? pFt->errorJs8() : pFt->error();
        if(!e.isEmpty())
            QMessageBox::warning(this, js8 ? "JS8" : "FT8 / FT4 / WSPR", e +
                                 (js8 ? "\n\nlibjs8.dll (JS8_src, built with MSYS2) must be next to the program."
                                      : "\n\nlibftx.dll (FT_src, built with MSYS2) must be next to the program."));
        return;
    }
    // the RTTY decoder off first (its mode and filter back - FT saves the receiver as it was)
    rtdOff(true);
    ftJs8 = js8;
    {
        QSettings ws(QDir::homePath() + "/MicronSDR/Options.ini", QSettings::IniFormat);
        ws.setValue("FT/LastWindow", js8 ? 1 : 0);
    }
    if(rxFocus != 0)
        setRxFocus(0);
    ftSavedMode = pModeBut->checkedId();
    ftSavedFreq = pGraph->pGl->GetDDSFreq() + pGraph->pGl->GetFilter();
    ftSavedFilterPos = pGraph->pGl->GetFilter();
    ftSavedZoom = pGraph->pGl->GetScaleGrid();
    ftSavedPivot = pGraph->pGl->zoomPos();
    ftView48k();                        // FT: 24 kHz on the screen (+-12 kHz), no zoom by hand
    pGraph->pGl->zoomLocked = true;
    ftBandSaved.clear();
    ftVolSaved.clear();
    ftCodecSaved = -1;
    ftOn = true;
    ftSilence();                        // the speaker silent while decoding
    ftButtonsUi();
    ftLockUi(true);
    // JS8: the main window wider to the left by the panel (the right edge stays); FTX: its window
    ftShowPanel();
    if(!js8)
        pFtPanel->setMode(mode);
    ftModeUi(js8 ? (int)FT_JS8 : pFtPanel->mode());
    ftPanelStart();                     // -> tuneRequest -> ftTune
    ftSettleBand = -1;                  // 30 s to settle (ftSettleCheck)
    ftAgcHold(true);                    // remote: the AGC of the server off
    qDebug() << "FT: on," << (js8 ? "JS8" : FtUnit::modeName(pFtPanel->mode()));
}

// FT off: the window, the controls, the frequency and the mode as before
void MicronSDR::ftExit()
{
    if(!ftOn)
        return;
    ftPanelStop();
    ftOn = false;
    autoAttFlush(true);                 // a step of ATT Auto waiting for the FT period: now
    ftAgcHold(false);                   // remote: the AGC as before (OnChangeMode below too)
    ftRemoteMode();                     // remote: the FTX of the server off
    ftButtonsUi();
    ftHidePanel();
    ftViewUi();                         // v416: the panorama back
    ftLockUi(false);
    for(auto it = ftBandSaved.begin(); it != ftBandSaved.end(); ++it)
    {
        OptBands[it.key()].CurrentModeIndex = it.value().first;
        OptBands[it.key()].Mode[DIGU].FilterIndex = it.value().second;
    }
    pGraph->pGl->zoomLocked = false;
    pGraph->pGl->setViewState(ftSavedZoom, ftSavedPivot);  // the zoom as before FT
    if(TrxMode != TX)
    {
        pGraph->pGl->SetFilter(ftSavedFilterPos);   // the panorama as before FT
        OnChangeStationFreq(ftSavedFreq);
    }
    int md = (pModeBut->button(ftSavedMode) && ftSavedMode != DRM) ? ftSavedMode : USB;
    if(ftExitMode >= 0 && pModeBut->button(ftExitMode))
        md = ftExitMode;                // ended by a mode button: that mode
    OnChangeMode(md);
    OnPitch(ui->slPitch->value());
    ftRestoreVolumes();                 // the sound card and the codec volumes back
    qDebug() << "FT: off";
}

// the transmitter of the FTX / JS8 window: MOX on at the start of its period (frame), off at the
// end (FtPanel / Js8Panel::pttRequest); the waveform replaces the microphone (txAudio). Refused
// (the window told): not started, MOX not allowed (band, ...)
void MicronSDR::ftPtt(bool on)
{
    ftLastTxMs = MicronTrx::monoMs();   // (its period: no receiver audio - not measured)
    auto aborted = [this](const QString &why) {
        if(ftJs8)
        {
            pJs8Panel->txAborted();
            pJs8Panel->txNote(why);
        }
        else
        {
            pFtPanel->txAborted();
            pFtPanel->txNote(why);
        }
    };
    if(on)
    {
        if(!ftOn || !ui->pbStart->isChecked() || !ui->pbMox->isEnabled() || ui->pbTone->isChecked() || twoToneOn)
        {
            aborted("TX not allowed now (the program not started, TONE on, MOX disabled on this band?)");
            qDebug() << "FT: TX refused";
            return;
        }
        const int lo = pOpt->ui.sbTxInFilterFreqDig->value(), hi = pOpt->ui.sbTxOutFilterFreqDig->value();
        const int f = ftJs8 ? pJs8Panel->txFreqHz() : pFtPanel->txFreqHz();
        const int bw = ftJs8 ? pJs8Panel->txBandwidthHz() : 90;
        if(f < lo || f + bw > hi)
        {
            const QString w = QString("TX %1 Hz: outside the DIGU TX filter %2 .. %3 Hz (Options -> Tx/Rx)").arg(f).arg(lo).arg(hi);
            if(ftJs8)
                pJs8Panel->txNote(w);
            else
                pFtPanel->txNote(w);
        }
        ftTxOn = true;
        if(ftRemoteTx())
        {
            // remote: the server keys its transmitter at the time (its tx_state then shows the
            // transmission here, as a PTT of the device)
            ftRemoteArm();
            return;
        }
        if(!ui->pbMox->isChecked())
        {
            ui->pbMox->setChecked(true);
            onMoxClicked(true);
            if(!ui->pbMox->isChecked())
            {
                ftTxOn = false;
                aborted("TX not allowed now (MOX refused)");
            }
        }
        return;
    }
    if(!ftTxOn)
        return;
    ftTxOn = false;
    if(ftRemoteTx())
        return;                         // the server ends its transmission itself (Halt TX: txHalted)
    if(ui->pbMox->isChecked())
    {
        ui->pbMox->setChecked(false);
        onMoxClicked(false);
    }
}

// the receiver to the dial frequency of the FT window (USB = DIGU, the 4.5 kHz filter)
void MicronSDR::ftTune(qint64 dial)
{
    if(!ftOn || txFreqLocked() || dial <= 0)
    {
        qDebug() << "FT: tune" << dial << "refused, on" << ftOn << "TX locked" << txFreqLocked();
        return;
    }
    ftTuning = true;
    OnChangeStationFreq((int)dial);
    ftTuning = false;
    if(!ftBandSaved.contains(CurrentBandIndex))
        ftBandSaved.insert(CurrentBandIndex, qMakePair(OptBands[CurrentBandIndex].CurrentModeIndex,
                                                       OptBands[CurrentBandIndex].Mode[DIGU].FilterIndex));
    if(pModeBut->checkedId() != DIGU)
        OnChangeMode(DIGU);             // the band memory may have brought its mode
    if(pFiltBut->checkedId() != FILTER4)
        OnChangeFilter(FILTER4);        // DIGU 50 .. 3050 Hz (3 kHz, as WSJT-X)
    OnPitch(ui->slPitch->value());      // pitch 0: the display = the dial frequency
    ftSilence();                        // a new band brought its own volume
    {
        // the filter (DIGU 50 .. 3050 Hz) in the middle of the screen: the screen centre
        // (the panorama centre + the zoom pivot offset) = the dial + the middle of the filter;
        // the device receiver stays on the dial
        double lo = 0, hi = 0;
        pGraph->pGl->GetBandFilter(lo, hi);
        int mid = (hi > lo) ? (int)lround((lo + hi) / 2.0) : 2300;
        mid = qBound(0, mid, 6000);
        // 24 kHz, no zoom by hand: the screen centre = the panorama centre at any window width
        ftView48k();
        const int dds = (int)dial + mid;
        pGraph->pGl->SetDDSFreq(dds);
        pGraph->pGl->SetFilter(-mid);
        OnChangeMainFreq(dds);
        if(pModeBut->checkedId() != DIGU)
            OnChangeMode(DIGU);
        if(pFiltBut->checkedId() != FILTER4)
            OnChangeFilter(FILTER4);
    }
    ftLockUi(true);                     // the band / mode change enabled some buttons again
    if(ftJs8)
        pJs8Panel->setDialShown(pGraph->pGl->GetDDSFreq() + pGraph->pGl->GetFilter());
    else
        pFtPanel->setDialShown(pGraph->pGl->GetDDSFreq() + pGraph->pGl->GetFilter());
    qDebug() << "FT: tune" << dial << "-> receiver" << (pGraph->pGl->GetDDSFreq() + pGraph->pGl->GetFilter())
             << "centre offset" << pGraph->pGl->GetFilter() << "zoom" << pGraph->pGl->GetScaleGrid() << "pivot" << pGraph->pGl->zoomPos() << "screen centre" << qint64(pGraph->pGl->viewCenterHz()) << "span" << qint64(pGraph->pGl->viewSpanHz()) << "mode" << pModeBut->checkedId() << "filter" << pFiltBut->checkedId();
}

// FT / JS8: 24 kHz on the screen (+-12 kHz; zoom 1 = the whole band scope, 1536 kHz), the pivot
// in the middle: the screen centre = the panorama centre at any window width
void MicronSDR::ftView48k()
{
    const int sr = pGraph->pGl->GetSampleRate();
    pGraph->pGl->setViewState(sr > 24000 ? sr / 24000.0 : 1.0, 0.0);
}

// FT: the speakers silent while decoding - the sound card (VOL, each band its own volume) and the
// codec speaker of Micron-TRX (CDC, one volume); both back when FT ends (ftRestoreVolumes)
void MicronSDR::ftSilence()
{
    if(!ftOn)
        return;
    const bool mute = ui->pbMute->isChecked();
    // the codec speaker: once a FT session
    if(ftCodecSaved < 0)
    {
        if(volCodec && mute)
            ftCodecSaved = saveVolume;      // muted: the slider stays at 0, Mute off brings 0
        else
            ftCodecSaved = codecVolume;
        if(volCodec && mute)
            saveVolume = 0;
        else if(volCodec)
            ui->slVol->setValue(0);         // -> onVolSlider: codecVolume 0
        codecVolume = 0;
        sendCodecVolume();
    }
    // the sound card: each band
    if(ftVolSaved.contains(CurrentBandIndex))
        return;                         // done on this band (a volume set by hand in FT stays)
    if(!volCodec && mute)
    {
        ftVolSaved.insert(CurrentBandIndex, saveVolume);
        saveVolume = 0;
        return;                         // muted: the slider stays at 0 anyway
    }
    ftVolSaved.insert(CurrentBandIndex, OptBands[CurrentBandIndex].Volume);
    if(volCodec)
        OnVolume(0);                    // the slider shows the codec: the sound card volume only
    else
        ui->slVol->setValue(0);
}

// FT off: the volumes of the sound card (each band FT went to) and of the codec as before FT
void MicronSDR::ftRestoreVolumes()
{
    const bool mute = ui->pbMute->isChecked();
    for(auto it = ftVolSaved.begin(); it != ftVolSaved.end(); ++it)
        if(it.key() != CurrentBandIndex)
            OptBands[it.key()].Volume = it.value();
    if(ftVolSaved.contains(CurrentBandIndex))
    {
        const int v = ftVolSaved.value(CurrentBandIndex);
        if(volCodec)
            OnVolume(v);                // (the slider shows the codec)
        else if(mute)
            saveVolume = v;             // Mute off brings it
        else
            ui->slVol->setValue(v);
    }
    ftVolSaved.clear();
    if(ftCodecSaved >= 0)
    {
        const int v = ftCodecSaved;
        ftCodecSaved = -1;
        if(volCodec && mute)
            saveVolume = v;
        else if(volCodec)
            ui->slVol->setValue(v);     // -> onVolSlider
        codecVolume = v;
        sendCodecVolume();
    }
}

void MicronSDR::ftLockUi(bool lock)
{
    SetLockBand(!lock);
    SetLockMode(true);                  // the mode buttons stay: one of them ends FT
    SetLockFilters(!lock);
    SetEnableFreqPanel(!lock);
    pVfoB->setEnabled(!lock);
    ui->pbLock->setEnabled(!lock);
    ui->pbGEN->setEnabled(!lock);
    if(pbSwl)
        pbSwl->setEnabled(!lock);
    for(int i = 0; i < SWL_BANDS - SWL_HF; i++)
        if(pbSwlExtra[i])
            pbSwlExtra[i]->setEnabled(!lock);
    ui->pbFdown->setEnabled(!lock);
    ui->pbFlist->setEnabled(!lock);
    ui->pbFup->setEnabled(!lock);
    ui->pbSplit->setEnabled(!lock);
    ui->pbRx2->setEnabled(!lock);
    pGraph->pGl->SetLockFilter(lock);
    pGraph->pGl->SetLockBandFilter(lock);
    pGraph->pGl->SetLockGrid(lock);
    if(!lock && ui->pbLock->isChecked())
        OnLock(true);                   // the Lock button was on before FT
}

void MicronSDR::ftButtonsUi()
{
    if(pbFTX)
        pbFTX->setChecked(ftOn && !ftJs8);
    if(pbJS8)
        pbJS8->setChecked(ftOn && ftJs8);
}

void MicronSDR::ftModeUi(int mode)
{
    Q_UNUSED(mode);                     // the mode is shown in the window itself
    ftButtonsUi();
    ftRemoteMode();
    ftViewUi();                         // v416
}

// v416: the FTX view of the panorama's place (WdgGraph::setFtxView) while FT8 / FT4 / WSPR is on:
// the waterfall 4 periods of the mode high, the map under it
void MicronSDR::ftViewUi()
{
    const bool on = ftOn && !ftJs8;
    if(on)
        pGraph->setFtxWaterfallHeight(pFtPanel->waterfallPeriodsHeight());
    pGraph->setFtxView(on);
}

bool MicronSDR::ftRemoteTx() const
{
    return ftOn && !ftJs8 && pSdrCtrl->isRemote() && pSdrCtrl->remoteAccess() != 2;
}

// the decoder / transmitter mode of the server: ours while FT8 / FT4 / WSPR is on (remote,
// controlling), else off (once: only the changes are sent)
void MicronSDR::ftRemoteMode()
{
    if(!pSdrCtrl->isRemote() || pSdrCtrl->remoteAccess() == 2)
    {
        ftRemoteModeSent.clear();
        return;
    }
    QString m = "off";
    if(ftRemoteTx())
    {
        const int md = pFtPanel->mode();
        m = md == FtUnit::FT4 ? "ft4" : md == FtUnit::WSPR ? "wspr" : "ft8";
    }
    if(m == ftRemoteModeSent || (ftRemoteModeSent.isEmpty() && m == "off"))
        return;
    ftRemoteModeSent = m;
    pSdrCtrl->remoteCommand("ftx:" + m + ";");
    qDebug().noquote() << "FT: remote - the FTX of the server" << m;
}

// the transmission on, to the server: its TX audio frequency, the period and the message (again
// for the same period: the new message from the same point of time)
void MicronSDR::ftRemoteArm()
{
    QString msg = pFtPanel->txMessageNow();
    msg.replace(';', ' ').replace(',', ' ');
    pSdrCtrl->remoteCommand(QString("ftx_rxtx:%1,%2;ftx_tx:%3,%4;").arg(pFtPanel->rxFreqHz()).arg(pFtPanel->txFreqHz())
                            .arg(pFtPanel->txPeriodIdx()).arg(msg));
    qDebug().noquote() << "FT: remote TX, period" << pFtPanel->txPeriodIdx() << msg;
}

// The controls of the TX speech processing (off in FDV): COMP, CPDR, Gate, the TX EQ, Leveler
void MicronSDR::fdvControls(bool fdv)
{
    QWidget *w[] = { ui->pbComp, ui->slComp, ui->pbCpdr, ui->slCpdr, ui->pbGate, ui->slGate,
                     pOpt->ui.groupBox_17 };
    for(QWidget *x : w)
        x->setEnabled(!fdv);
    if(fdv && ui->pbEqTx->isChecked())
    {
        ui->pbEqRx->setChecked(true);       // the EQ shows the RX bands
        OnEqModeChanged(0);
    }
    ui->pbEqTx->setEnabled(!fdv && !pOpt->ui.chbVacEnable->isChecked());
}

// the arrow of the FDV button: the FreeDV mode; the FDV mode comes on with it
void MicronSDR::fdvSelectMode(int m)
{
    if(m != pFdv->mode())
        fdvCallSerial = 0;              // the library starts its count again with the mode
    pFdv->setMode(m);
    pAgFdv->actions().at(qBound(0, m, FdvUnit::MODES - 1))->setChecked(true);
    ui->pbFDV->setToolTip(QString("FreeDV: %1 (the mode: the arrow)").arg(FdvUnit::modeName(m)));
    if(pModeBut->checkedId() != FDV && ui->pbFDV->isEnabled() && TrxMode != TX)
        ui->pbFDV->click();                 // -> OnChangeMode(FDV) -> fdvUpdate
    else
    {
        if(pModeBut->checkedId() == FDV && pFiltBut->checkedId() >= 0)
            OnChangeFilter(pFiltBut->checkedId());      // the band of the new FreeDV mode
        fdvUpdate();
    }
}

// The FreeDV receiver works on RX1 while it is in FDV (the speech replaces its audio), the
// meter shows SNR / sync. The library is loaded at the first use.
void MicronSDR::fdvUpdate()
{
    bool on = (pDsp->SdrMode == FDV);
    if(on && !pFdv->load())
    {
        on = false;
        if(!fdvWarned)
        {
            fdvWarned = true;
            QMessageBox::warning(this, "FreeDV", "FreeDV is not available:\n" + pFdv->error() +
                                 "\n\nlibfdv.dll and libcodec2.dll must be next to MicronSDR.exe.");
        }
    }
    pFdv->setRxOn(on);
    pSmeter->SetFdv(on, FdvUnit::modeName(pFdv->mode()));
    if(pFdvPanel)
    {
        // the free text panel: FDV, not RADE, Free text on
        const bool panel = on && pFdv->mode() != FdvUnit::RADE && pOpt->chbFdvFreeText->isChecked();
        pFdvPanel->setTextChannel(pFdv->hasText());
        if(panel && !pFdvPanel->isVisible())
            pFdvPanel->clearRx();
        pFdvPanel->setOn(panel);
    }
}

// PTT released in FDV: the transmission goes on until the library has sent the end of the over
// (RADE: the EOO frame with the callsign + 200 ms; others: 200 ms), at most 1.5 s. True: wait
// (txUpdate is called again by fdvTailTimer).
bool MicronSDR::fdvTailWait()
{
    if(!pFdv->txOn())
        return false;
    const qint64 now = MicronTrx::monoMs();
    if(!fdvTailing)
    {
        fdvTailing = true;
        fdvTailMs = now;
        pFdv->txStop();
        fdvTailTimer->start();
        return true;
    }
    FdvUnit::Status st;
    pFdv->status(&st);
    if(pFdv->txOn() && now - fdvTailMs < 1500)
        return true;
    fdvTailing = false;
    return false;
}

void MicronSDR::OnChangeFilter(int Filter)
{
    pFiltBut->button(Filter)->setChecked(true);
    int PitchVal;
    int HighFreq = 0, LowFreq = -3000;
    int Foffset = 50;
    OptBands[CurrentBandIndex].Mode[OptBands[CurrentBandIndex].CurrentModeIndex].FilterIndex = Filter;
    int CurrMode, CurrFilterIdx;
    CurrMode = OptBands[CurrentBandIndex].CurrentModeIndex;
    CurrFilterIdx = OptBands[CurrentBandIndex].Mode[OptBands[CurrentBandIndex].CurrentModeIndex].FilterIndex;
    ui->sbVarHighFreq->setValue(OptBands[CurrentBandIndex].Mode[CurrMode].VarFilterH);
    ui->sbVarLowFreq->setValue(OptBands[CurrentBandIndex].Mode[CurrMode].VarFilterL);
    if(pModeBut->checkedId() == CWL || pModeBut->checkedId() == CWU)
    {
        PitchVal = (pModeBut->checkedId() == CWL) ? -OptBands[CurrentBandIndex].Pitch : OptBands[CurrentBandIndex].Pitch;
        switch(pFiltBut->checkedId())
        {
            case 0:
                HighFreq = PitchVal + 12;
                LowFreq = PitchVal - 12;
                ui->sbVarHighFreq->setValue(HighFreq);
                ui->sbVarLowFreq->setValue(LowFreq);
            break;
            case 1:
                HighFreq = PitchVal + 25;
                LowFreq = PitchVal - 25;
                ui->sbVarHighFreq->setValue(HighFreq);
                ui->sbVarLowFreq->setValue(LowFreq);
            break;
            case 2:
                HighFreq = PitchVal + 50;
                LowFreq = PitchVal - 50;
                ui->sbVarHighFreq->setValue(HighFreq);
                ui->sbVarLowFreq->setValue(LowFreq);
            break;
            case 3:
                HighFreq = PitchVal + 100;
                LowFreq = PitchVal - 100;
                ui->sbVarHighFreq->setValue(HighFreq);
                ui->sbVarLowFreq->setValue(LowFreq);
            break;
            case 4:
                HighFreq = PitchVal + 150;
                LowFreq = PitchVal - 150;
                ui->sbVarHighFreq->setValue(HighFreq);
                ui->sbVarLowFreq->setValue(LowFreq);
            break;
            case 5:
                HighFreq = PitchVal + 250;
                LowFreq = PitchVal - 250;
                ui->sbVarHighFreq->setValue(HighFreq);
                ui->sbVarLowFreq->setValue(LowFreq);
            break;
            case 6:
                HighFreq = PitchVal + 325;
                LowFreq = PitchVal - 325;
                ui->sbVarHighFreq->setValue(HighFreq);
                ui->sbVarLowFreq->setValue(LowFreq);
            break;
            case 7:
                HighFreq = PitchVal + 500;
                LowFreq = PitchVal - 500;
                ui->sbVarHighFreq->setValue(HighFreq);
                ui->sbVarLowFreq->setValue(LowFreq);
            break;
            case 8:
                HighFreq = OptBands[CurrentBandIndex].Mode[CurrMode].VarFilterH;
                LowFreq  = OptBands[CurrentBandIndex].Mode[CurrMode].VarFilterL;
                ui->sbVarHighFreq->setValue(HighFreq);
                ui->sbVarLowFreq->setValue(LowFreq);
            break;
            default:
            break;
        }
    }
    else if(pModeBut->checkedId() == FDV)
    {
        // FreeDV: upper sideband, the band of the FreeDV mode (RF bandwidth, centred at 1500 Hz)
        // with 100 Hz on each side for the tuning; the filter buttons are locked
        fdvBand(&LowFreq, &HighFreq, 100);
        ui->sbVarHighFreq->setValue(HighFreq);
        ui->sbVarLowFreq->setValue(LowFreq);
    }
    else if(pModeBut->checkedId() == LSB || pModeBut->checkedId() == USB)
    {
        switch(pFiltBut->checkedId())
        {
            case 0:
                HighFreq = (pModeBut->checkedId() == LSB) ? - Foffset : (Foffset + 1800);
                LowFreq = (pModeBut->checkedId() == LSB) ? - (Foffset + 1800) : Foffset;
            break;
            case 1:
                HighFreq = (pModeBut->checkedId() == LSB) ? - Foffset : (Foffset + 2000);
                LowFreq = (pModeBut->checkedId() == LSB) ? - (Foffset + 2000) : Foffset;
            break;
            case 2:
                HighFreq = (pModeBut->checkedId() == LSB) ? - Foffset : (Foffset + 2400);
                LowFreq = (pModeBut->checkedId() == LSB) ? - (Foffset + 2400) : Foffset;
            break;
            case 3:
                HighFreq = (pModeBut->checkedId() == LSB) ? - Foffset : (Foffset + 2700);
                LowFreq = (pModeBut->checkedId() == LSB) ? - (Foffset + 2700) : Foffset;
            break;
            case 4:
                HighFreq = (pModeBut->checkedId() == LSB) ? - Foffset : (Foffset + 3000);
                LowFreq = (pModeBut->checkedId() == LSB) ? - (Foffset + 3000) : Foffset;
            break;
            case 5:
                HighFreq = (pModeBut->checkedId() == LSB) ? - Foffset : (Foffset + 3300);
                LowFreq = (pModeBut->checkedId() == LSB) ? - (Foffset + 3300) : Foffset;
            break;
            case 6:
                HighFreq = (pModeBut->checkedId() == LSB) ? - Foffset : (Foffset + 3700);
                LowFreq = (pModeBut->checkedId() == LSB) ? - (Foffset + 3700) : Foffset;
            break;
            case 7:
                HighFreq = (pModeBut->checkedId() == LSB) ? - Foffset : (Foffset + 4500);
                LowFreq = (pModeBut->checkedId() == LSB) ? - (Foffset + 4500) : Foffset;
            break;
            case 8:
                HighFreq = OptBands[CurrentBandIndex].Mode[CurrMode].VarFilterH;
                LowFreq  = OptBands[CurrentBandIndex].Mode[CurrMode].VarFilterL;
            break;
            default:
            break;
        }
        ui->sbVarHighFreq->setValue(HighFreq);
        ui->sbVarLowFreq->setValue(LowFreq);
    }
    else if(pModeBut->checkedId() == DIGL || pModeBut->checkedId() == DIGU)
    {
        switch(pFiltBut->checkedId())
        {
            case 0:
                HighFreq = (pModeBut->checkedId() == DIGL) ? - Foffset : (Foffset + 1800);
                LowFreq = (pModeBut->checkedId() == DIGL) ? - (Foffset + 1800) : Foffset;
            break;
            case 1:
                HighFreq = (pModeBut->checkedId() == DIGL) ? - Foffset : (Foffset + 2000);
                LowFreq = (pModeBut->checkedId() == DIGL) ? - (Foffset + 2000) : Foffset;
            break;
            case 2:
                HighFreq = (pModeBut->checkedId() == DIGL) ? - Foffset : (Foffset + 2400);
                LowFreq = (pModeBut->checkedId() == DIGL) ? - (Foffset + 2400) : Foffset;
            break;
            case 3:
                HighFreq = (pModeBut->checkedId() == DIGL) ? - Foffset : (Foffset + 2700);
                LowFreq = (pModeBut->checkedId() == DIGL) ? - (Foffset + 2700) : Foffset;
            break;
            case 4:
                HighFreq = (pModeBut->checkedId() == DIGL) ? - Foffset : (Foffset + 3000);
                LowFreq = (pModeBut->checkedId() == DIGL) ? - (Foffset + 3000) : Foffset;
            break;
            case 5:
                HighFreq = (pModeBut->checkedId() == DIGL) ? - Foffset : (Foffset + 3300);
                LowFreq = (pModeBut->checkedId() == DIGL) ? - (Foffset + 3300) : Foffset;
            break;
            case 6:
                HighFreq = (pModeBut->checkedId() == DIGL) ? - Foffset : (Foffset + 3700);
                LowFreq = (pModeBut->checkedId() == DIGL) ? - (Foffset + 3700) : Foffset;
            break;
            case 7:
                HighFreq = (pModeBut->checkedId() == DIGL) ? - Foffset : (Foffset + 4500);
                LowFreq = (pModeBut->checkedId() == DIGL) ? - (Foffset + 4500) : Foffset;
            break;
            case 8:
                HighFreq = OptBands[CurrentBandIndex].Mode[CurrMode].VarFilterH;
                LowFreq  = OptBands[CurrentBandIndex].Mode[CurrMode].VarFilterL;
            break;
            default:
            break;
        }
        ui->sbVarHighFreq->setValue(HighFreq);
        ui->sbVarLowFreq->setValue(LowFreq);
    }
    else if(pModeBut->checkedId() == AM || pModeBut->checkedId() == FMN || pModeBut->checkedId() == SAM || pModeBut->checkedId() == DSB)
    {
        switch(pFiltBut->checkedId())
        {
            case 0:
                HighFreq = 1250;
                LowFreq = -1250;
            break;
            case 1:
                HighFreq = 1500;
                LowFreq = -1500;
            break;
            case 2:
                HighFreq = 1650;
                LowFreq = -1650;
            break;
            case 3:
                HighFreq = 2000;
                LowFreq = -2000;
            break;
            case 4:
                HighFreq = 2500;
                LowFreq = -2500;
            break;
            case 5:
                HighFreq = 3250;
                LowFreq = -3250;
            break;
            case 6:
                HighFreq = 4000;
                LowFreq = -4000;
            break;
            case 7:
                HighFreq = 5000;
                LowFreq = -5000;
            break;
            case 8:
                HighFreq = OptBands[CurrentBandIndex].Mode[CurrMode].VarFilterH;
                LowFreq  = OptBands[CurrentBandIndex].Mode[CurrMode].VarFilterL;
            break;
            default:
            break;
        }
        ui->sbVarHighFreq->setValue(HighFreq);
        ui->sbVarLowFreq->setValue(LowFreq);
    }
    else if(pModeBut->checkedId() == DRM)
    {
        HighFreq = 5000;
        LowFreq = -5000;
        ui->sbVarHighFreq->setValue(HighFreq);
        ui->sbVarLowFreq->setValue(LowFreq);
    }
    RxFilterHigh = HighFreq;
    RxFilterLow = LowFreq;
    dspRx()->SetFilter(LowFreq, HighFreq, 2048, RX);
    pGraph->pGl->SetBandFilter(LowFreq, HighFreq);
    if(ui->pbMox->isChecked())
        SetTxFilter();
}

void MicronSDR::OnEqOn(bool IsOn)
{
    if(ui->pbEqRx->isChecked())
    {
        EqRxOn = IsOn;
        ui->pbEqOn->setChecked(EqRxOn);
        pDsp->SetGrphRxEQcmd(EqRxOn);
        if(dsp2Opened) pDsp2->SetGrphRxEQcmd(EqRxOn);
    }
    else
    {
        EqTxOn = IsOn;
        ui->pbEqOn->setChecked(EqTxOn);
        dspTx()->SetGrphTXEQcmd(EqTxOn);
        qDebug() << "TX: EQ on" << EqTxOn;
    }
    OnDspEq(true);
}

void MicronSDR::OnDspEq(bool)
{
    if(pOpt->ui.chbVacEnable->isChecked() || ui->pbVoicePlay->isChecked() || ui->pbVoiceRec->isChecked())
    {
        pDsp->SetGrphRxEQcmd(false);
        if(dsp2Opened) pDsp2->SetGrphRxEQcmd(false);
        dspTx()->SetGrphTXEQcmd(false);
        ui->pbEqOn->setEnabled(false);
        ui->pbEqRx->setEnabled(false);
        ui->pbEqTx->setEnabled(false);
        ui->swEq1k5Hz->setEnabled(false);
        ui->swEq400Hz->setEnabled(false);
        ui->swEq6kHz->setEnabled(false);
    }
    else
    {
        pDsp->SetGrphRxEQcmd(EqRxOn);
        if(dsp2Opened) pDsp2->SetGrphRxEQcmd(EqRxOn);
        dspTx()->SetGrphTXEQcmd(EqTxOn);
        ui->pbEqOn->setEnabled(true);
        ui->pbEqRx->setEnabled(true);
        ui->pbEqTx->setEnabled(true);
        ui->swEq1k5Hz->setEnabled(true);
        ui->swEq400Hz->setEnabled(true);
        ui->swEq6kHz->setEnabled(true);
    }
}

void MicronSDR::OnEqModeChanged(int Number)
{
    if(Number == 0)
        ui->pbEqOn->setChecked(EqRxOn);
    else
        ui->pbEqOn->setChecked(EqTxOn);

    OnEqOn(ui->pbEqOn->isChecked());
    if(Number == 0)
        EqTxMode = false;
    else
        EqTxMode = true;

    ui->swEq400Hz->setCurrentIndex(Number);
    ui->swEq1k5Hz->setCurrentIndex(Number);
    ui->swEq6kHz->setCurrentIndex(Number);
}

void MicronSDR::OnEqTxChanged(int Value)
{
    int EqBuf[4];
    EqBuf[0] = 0;
    EqBuf[1] = ui->slTxEq400->value();
    EqBuf[2] = ui->slTxEq1k5->value();
    EqBuf[3] = ui->slTxEq6k->value();
    dspTx()->SetTxEQ(EqBuf);
    qDebug() << "TX: EQ 400" << EqBuf[1] << "1k5" << EqBuf[2] << "6k" << EqBuf[3] << "on" << EqTxOn;
}

void MicronSDR::OnEqRxChanged(int Value)
{
    int EqBuf[4];
    EqBuf[0] = 0;
    EqBuf[1] = ui->slRxEq400->value();
    EqBuf[2] = ui->slRxEq1k5->value();
    EqBuf[3] = ui->slRxEq6k->value();
    pDsp->SetGrphRxEQ(EqBuf);
    if(dsp2Opened) pDsp2->SetGrphRxEQ(EqBuf);
}

void MicronSDR::OnSql(bool State)
{
    ui->pbSql->setChecked(State);
    dspRx()->SetSquelchState(State);
    OptBands[CurrentBandIndex].Mode[OptBands[CurrentBandIndex].CurrentModeIndex].SqlEnable = State;
    ui->pbSql->setChecked(State);
    pSM->ui.pbSql->setChecked(State);
}

void MicronSDR::OnSql(int Value)
{
    ui->slSql->setValue(Value);
    dspRx()->SetSquelchVal((double)Value);
    OptBands[CurrentBandIndex].Mode[OptBands[CurrentBandIndex].CurrentModeIndex].SqlValue = Value;
}

void MicronSDR::OnGate(bool State)
{
    dspTx()->SetTxSquelchSt(State);
    OptBands[CurrentBandIndex].Mode[OptBands[CurrentBandIndex].CurrentModeIndex].GateEnable = State;
    ui->pbGate->setChecked(State);
}

void MicronSDR::OnGate(int Value)
{
    ui->slGate->setValue(Value);
    dspTx()->SetTxSquelchVal((double)Value);        // WDSP TX noise gate: dB of the microphone full scale
    OptBands[CurrentBandIndex].Mode[OptBands[CurrentBandIndex].CurrentModeIndex].GateValue = Value;
}

// As in Thetis (WDSP TXA): COMP = the compressor (speech processor), 0 .. 20 dB; CPDR = the CFC
// (multiband compander), pre-compression 0 .. 10 dB; Gate = the TX noise gate (AM squelch)
void MicronSDR::OnComp(bool State)
{
    ui->pbComp->setChecked(State);
    OptBands[CurrentBandIndex].Mode[OptBands[CurrentBandIndex].CurrentModeIndex].CompEnable = State;
    dspTx()->SetTxAgcFFCompression((double)ui->slComp->value());
    dspTx()->SetTxAgcFF(State);
    qDebug() << "TX: COMP" << State << ui->slComp->value() << "dB";
}

void MicronSDR::OnComp(int Value)
{
    ui->slComp->setValue(Value);
    OptBands[CurrentBandIndex].Mode[OptBands[CurrentBandIndex].CurrentModeIndex].CompValue = Value;
    dspTx()->SetTxAgcFFCompression((double)Value);
}

void MicronSDR::OnCpdr(bool State)
{
    OptBands[CurrentBandIndex].Mode[OptBands[CurrentBandIndex].CurrentModeIndex].CpdrEnable = State;
    dspTx()->SetTxCompand(0.1*(double)ui->slCpdr->value());
    dspTx()->SetTxCompandSt(State ? 1 : 0);
    qDebug() << "TX: CPDR" << State << ui->slCpdr->value() << "dB";
}

void MicronSDR::OnCpdr(int Value)
{
    ui->slCpdr->setValue(Value);
    OptBands[CurrentBandIndex].Mode[OptBands[CurrentBandIndex].CurrentModeIndex].CpdrValue = Value;
    dspTx()->SetTxCompand(0.1*(double)Value);
}

void MicronSDR::OnNr(bool Val)
{
    ui->pbNr->setChecked(Val);
    dspRx()->SetNr(Val);
    OptBands[CurrentBandIndex].Mode[OptBands[CurrentBandIndex].CurrentModeIndex].NrEnable = Val;
}

void MicronSDR::OnAnf(bool Val)
{
    ui->pbAnf->setChecked(Val);
    dspRx()->SetAnf(Val);
    OptBands[CurrentBandIndex].Mode[OptBands[CurrentBandIndex].CurrentModeIndex].AnfEnable = Val;
}

void MicronSDR::OnLock(bool Val)
{
    ui->pbLock->setChecked(Val);
    SetLockBand(!Val);
    SetLockMode(!Val);
    SetEnableFreqPanel(!Val);
    pGraph->pGl->SetLockBandFilter(Val);
    pGraph->pGl->SetLockFilter(Val);
    pGraph->pGl->SetLockGrid(Val);
    pVfoB->setEnabled(!Val);
    ui->pbFdown->setEnabled(!Val);
    ui->pbFlist->setEnabled(!Val);
    ui->pbFup->setEnabled(!Val);
}

void MicronSDR::OnNb(bool Val)
{
    ui->pbNb->setChecked(Val);
    dspRx()->SetNB(Val);
    OptBands[CurrentBandIndex].Mode[OptBands[CurrentBandIndex].CurrentModeIndex].Nb1Enable = Val;
}

void MicronSDR::OnNb2(bool Val)
{
    ui->pbNb2->setChecked(Val);
    dspRx()->SetSdrOm(Val);
    OptBands[CurrentBandIndex].Mode[OptBands[CurrentBandIndex].CurrentModeIndex].Nb2Enable = Val;
}

void MicronSDR::OnBin(bool Val)
{
    ui->pbBin->setChecked(Val);
    dspRx()->SetBin(Val);
    OptBands[CurrentBandIndex].Mode[OptBands[CurrentBandIndex].CurrentModeIndex].BinEnable = Val;
}

void MicronSDR::OnOptChangeNrVals(int val)
{
    pDsp->SetNrVals((double)pOpt->ui.sbNrTaps->value(), (double)pOpt->ui.sbNrDelay->value(), 0.0001*(double)pOpt->ui.sbNrGain->value(), 0.0000001*(double)pOpt->ui.sbNrLeak->value());
    if(dsp2Opened) pDsp2->SetNrVals((double)pOpt->ui.sbNrTaps->value(), (double)pOpt->ui.sbNrDelay->value(), 0.0001*(double)pOpt->ui.sbNrGain->value(), 0.0000001*(double)pOpt->ui.sbNrLeak->value());
    applyNr();                              // the NR of the QUISK receiver (v385)
}

// the NR method and its settings (NrSettings.h) to both receivers
void MicronSDR::applyNr()
{
    pDsp->setNrMode(nrType, nrPar);
    if(pDsp2) pDsp2->setNrMode(nrType, nrPar);
}

// the NR method (the menu of the NR button): NrParams::Method = QRxChain::NrType
void MicronSDR::setNrType(int type)
{
    nrType = std::clamp(type, 0, 2);
    QString name;
    for(QAction *a : pAgNr->actions())
        if(a->data().toInt() == nrType)
        {
            a->setChecked(true);
            name = a->text();
        }
    ui->pbNr->setToolTip("Noise reduction: " + name + " (the method: the arrow, its settings: the right mouse button)");
    if(pNrWin)
        pNrWin->selectMethod(nrType);   // v387: the open window follows the menu
    applyNr();
}

// the right mouse button on NR: the settings of the three methods, on the tab of the chosen one;
// every change goes to the receivers at once and into Options.ini
void MicronSDR::showNrSettings()
{
    if(!pNrWin)
    {
        const char *dfWhy = "";
        DfnrFilter::api(nullptr, &dfWhy);
        const QRxWdsp *w = DspUnit::wdsp();
        const bool extras = w && w->audioSetNNRTuning && w->audioSetEMNRPost2;
        const bool mask = w && w->audioSetEMNRMask;
        pNrWin = new NrSettingsWindow(nrPar, extras, mask, QString(dfWhy), this);
        // v387: NR on - another tab switches the active NR to that method (as its menu would;
        // DFNNR only when it can run); NR off - the tabs are only the settings
        connect(pNrWin, &NrSettingsWindow::tabChosen, this, [this](int m) {
            if(!ui->pbNr->isChecked() || m == nrType)
                return;
            for(QAction *a : pAgNr->actions())
                if(a->data().toInt() == m && a->isEnabled())
                {
                    setNrType(m);
                    QSettings st(QDir::homePath() + "/MicronSDR/Options.ini", QSettings::IniFormat);
                    NrParams::saveMethod(st, nrType);
                }
        });
        connect(pNrWin, &NrSettingsWindow::changed, this, [this](const NrParams &p) {
            nrPar = p;
            applyNr();
            QSettings st(QDir::homePath() + "/MicronSDR/Options.ini", QSettings::IniFormat);
            nrPar.save(st);
        });
    }
    else
        pNrWin->setParams(nrPar);
    pNrWin->showMethod(nrType);
}

void MicronSDR::OnOptChangeAgcVals(int val)
{
    pDsp->SetRxAgcAttack(pOpt->ui.sbAgcAttak->value());
    if(dsp2Opened) pDsp2->SetRxAgcAttack(pOpt->ui.sbAgcAttak->value());
    pDsp->SetRxAgcDecay(pOpt->ui.sbAgcDecay->value());
    if(dsp2Opened) pDsp2->SetRxAgcDecay(pOpt->ui.sbAgcDecay->value());
    pDsp->SetRxAgcHang(pOpt->ui.sbAgcHang->value());
    if(dsp2Opened) pDsp2->SetRxAgcHang(pOpt->ui.sbAgcHang->value());
    pDsp->SetRxAgcHangThreshold(pOpt->ui.sbAgcHangThresh->value());
    if(dsp2Opened) pDsp2->SetRxAgcHangThreshold(pOpt->ui.sbAgcHangThresh->value());
    pDsp->SetRxAgcSlope(pOpt->ui.sbAgcSlope->value());
    if(dsp2Opened) pDsp2->SetRxAgcSlope(pOpt->ui.sbAgcSlope->value());
}

void MicronSDR::OnOptChangeNbsVals(int val)
{
    pDsp->SetNBvals(0.165*(double)pOpt->ui.sbNb1Thr->value());
    if(dsp2Opened) pDsp2->SetNBvals(0.165*(double)pOpt->ui.sbNb1Thr->value());
    pDsp->SetSdrOmvals(0.165*(double)pOpt->ui.sbNb2Thr->value());
    if(dsp2Opened) pDsp2->SetSdrOmvals(0.165*(double)pOpt->ui.sbNb2Thr->value());
}

void MicronSDR::OnOptChangeAnfVals(int val)
{
    pDsp->SetANFvals((double)pOpt->ui.sbAnfTaps->value(), (double)pOpt->ui.sbAnfDelay->value(), 0.0001*(double)pOpt->ui.sbAnfGain->value(), 0.0000001*(double)pOpt->ui.sbAnfLeak->value());
    if(dsp2Opened) pDsp2->SetANFvals((double)pOpt->ui.sbAnfTaps->value(), (double)pOpt->ui.sbAnfDelay->value(), 0.0001*(double)pOpt->ui.sbAnfGain->value(), 0.0000001*(double)pOpt->ui.sbAnfLeak->value());
    // QUISK receiver: the ANF of WDSP; Gain 10 -> two_mu 1e-4, Leak 1 -> gamma 0.1 (WDSP defaults)
    const double mu = 0.00001 * pOpt->ui.sbAnfGain->value(), gamma = 0.1 * pOpt->ui.sbAnfLeak->value();
    pDsp->setAnfWdsp(pOpt->ui.sbAnfTaps->value(), pOpt->ui.sbAnfDelay->value(), mu, gamma);
    if(pDsp2) pDsp2->setAnfWdsp(pOpt->ui.sbAnfTaps->value(), pOpt->ui.sbAnfDelay->value(), mu, gamma);
}

void MicronSDR::OnOptChangeSampleRate(int index)
{
    int tmpRxOsc  = pGraph->pGl->GetDDSFreq();
    int tmpFilter = pGraph->pGl->GetFilter();
    pDsp->SetSampleRate(pOpt->getSampleRate());
    if(dsp2Opened)
        pDsp2->SetSampleRate(pOpt->getSampleRate());
    pGraph->pGl->SetSampleRate(SdrPlugin::panoramaSpanHz());     // band scope (BS0) width, not the DSP rate
    pVoiceRec->setSampleRate(pOpt->getSampleRate());
    pGraph->pGl->SetDDSFreq(tmpRxOsc);
    pGraph->pGl->SetFilter(tmpFilter);
}

// The receiver delay (QUISK filters + AGC look-ahead) in samples at sr; the longer of the two
// receivers. Replaces the old DttSP "RX buffer size": the receivers have no DSP block now.
int MicronSDR::rxPipeSamples(int sr)
{
    double ms = pDsp ? pDsp->quiskRxDelayMs() : 0.0;
    if(pDsp2 && dsp2Opened)
        ms = qMax(ms, pDsp2->quiskRxDelayMs());
    return qMax(256, (int)(ms * sr / 1000.0 + 0.5));
}

void MicronSDR::OnOptAgcSlope(int val)
{
    pDsp->SetRxAgcSlope(val);
    if(dsp2Opened) pDsp2->SetRxAgcSlope(val);
}

void MicronSDR::OnOptAgcAttak(int val)
{
    pDsp->SetRxAgcAttack(val);
    if(dsp2Opened) pDsp2->SetRxAgcAttack(val);
}

void MicronSDR::OnOptAgcDecay(int val)
{
    pDsp->SetRxAgcDecay(val);
    if(dsp2Opened) pDsp2->SetRxAgcDecay(val);
}

void MicronSDR::OnOptAgcHang(int val)
{
    pDsp->SetRxAgcHang(val);
    if(dsp2Opened) pDsp2->SetRxAgcHang(val);
}

void MicronSDR::OnOptAgcHangThr(int val)
{
    pDsp->SetRxAgcHangThreshold(val);
    if(dsp2Opened) pDsp2->SetRxAgcHangThreshold(val);
}

void MicronSDR::OnOptChangeWindow(int Window)
{
    pDsp->SetWindow((Windowtype)Window);
}

void MicronSDR::OnStart(bool Start)
{
    if(!Start && ftOn)
        ftExit();                       // Stop ends FT: the mode, frequency, window as before
   if(true)
    {
        if(Start && pOpt->fwLoader->isBusy())
        {
            ui->pbStart->setChecked(false);     // Options -> Firmware is writing: no Start now
            return;
        }
        ui->pbStart->setChecked(Start);
        if(Start)
        {
            if(isStarted == true)
                return;
            // Options -> Firmware may have the device: it is released (after a successful
            // writing the device restarts with the new FirmWare first)
            if(pOpt->fwLoader->hasDevice())
            {
                pOpt->fwLoader->shutdown();
                QThread::msleep(1500);          // the device restarts
            }
            isStarted = true;
            pOpt->ui.cbSdrType->setEnabled(false);

            int plugidx = pOpt->ui.cbSdrType->currentIndex();
            QString plugpath = pOpt->ui.cbSdrType->itemData(plugidx).toString();
            pSdrCtrl->onSdrPluginChanged(plugpath);
            pSdrCtrl->SoundCardSampleRateChanged((int)pOpt->getSampleRate());
            OnLock(ui->pbLock->isChecked());
            if(pMem->isWavPlay())
            {
                if(pMem->sampleRateIndex() < 0)
                {
                    qWarning() << "MicronSDR: OnStart(): Incorrect sample rate!";
                    goto StopSun1;
                }
            }
            // RX<->TX: no silence (the device switches its relay itself: TX delay, hang time),
            // only a 5 ms fade-in against clicks - CW needs fast switching
            calcVectorRamp(pOpt->getSampleRate(), 0, 5);
            pOpt->OnGlitchCompChanged(0);
            if(pMem->isPlay())
                setLock(LOCK_MOX | LOCK_TONE);
            else
                setLock(LOCK_DIDABLE);

            ui->pbTone->setEnabled(true);
            pDsp->SetSampleRate(pOpt->getSampleRate());
            // the panorama comes from the device band scope (BS0)
            pDsp->SetDcBlock(true);
            pDsp->SetRx1Volume(ui->slRx1Vol->value());
            pDsp->SetAudioSize(pOpt->ui.cbPaBufferSize->currentText().toInt());
            pDsp->AudioReset();             // after the sizes (see configureDspTx)
            pDsp->SetRx1Osc((float)(-pGraph->pGl->GetFilter()));
            applyLeveler();
            if(dsp2Opened)
                configureDsp2();
            ensureDspTx();                  // the transmitter DSP: opened once, fed while receiving

            SetVhfOsc(pOpt->ui.sbVhfOsc->value());
            SetUhfOsc(pOpt->ui.sbUhfOsc->value());

            pSdrCtrl->SetSdrType((SDR_DEVICE)pOpt->ui.cbSdrType->currentIndex());
            pSdrCtrl->setMute(ui->pbMute->isChecked());
            // v382: the start's attenuator / LNA in the device's very first UCP, as AetherSDR's
            // MicronTransport::start (setAttLna before the device is opened): ATT Auto from the
            // most attenuation (31 dB, the smooth start of v319), a manual ATT as set; the LNA as
            // its button. Before, the first frames came with the device's own defaults (ATT 0 dB)
            // and showed ADC CLIP until the program's ATT reached the device.
            if(attAuto)
            {
                autoGain = -31;
                cmdAtt = 31;
            }
            else
                setManualAttState(qBound(0, attLastManual, 3));
            cmdLna = lnaOn;
            cmdMs = MicronTrx::monoMs();
            pSdrCtrl->setAttLna(cmdAtt, cmdLna);
            if(pSdrCtrl->Start() != 0)
            {
                qWarning() << "MicronSDR: OnStart(): SDR control can't started!";
                goto StopSun1;
            }
            if(!pMem->isWavPlay())
            {
                selectBand(CurrentBandIndex, BAND_LIVE);
                OnPitch(ui->slPitch->value());
            }
            pAudThr->setFrameSize(256<<pOpt->ui.cbPaBufferSize->currentIndex());
            if(pOpt->ui.chbVacEnable->isChecked())
            {
                pVac->open(pOpt->ui.cbPaVacSampleRate->currentText().toInt(),  pOpt->ui.cbPaSampleRate->currentText().toInt());
                pVac->setInGain((float)pOpt->ui.sbVacRxGain->value());
                pVac->setOutGain((float)pOpt->ui.sbVacTxGain->value());
                VacOpt.cbPaDriverIndex = pOpt->ui.cbPaVacDriver->currentIndex();
                VacOpt.cbPaOutIndex = pOpt->ui.cbPaVacOut->currentIndex();
                VacOpt.cbPaInIndex = pOpt->ui.cbPaVacIn->currentIndex();
                VacOpt.cbPaChannelsIndex = 0;
                VacOpt.cbPaSampleRate = pOpt->ui.cbPaVacSampleRate->currentText().toInt();
                VacOpt.cbPaBufferSizeIndex = pOpt->ui.cbPaVacBufferSize->currentIndex()+1;
                VacOpt.sbPaLattency = pOpt->ui.sbPaVacLattency->value();
                VacOpt.sbDdsMul = 0;
                pPaVac->setParam(&VacOpt);
                pPaVac->start(VacCallBack);
                pVac->reset();
            }
            pMem->pIqList->setSampleRate(pOpt->getSampleRate());
            pMem->setCentralFreq(pGraph->pGl->GetDDSFreq());
            OnMox(RX);
            OnMute(ui->pbMute->isChecked());
            pGraph->pGl->SetFilter2(-pGraph->pGl->GetDDSFreq() + pVfoB->value());
            pGraph->pGl->Start();
            pGraph->pGl->startLevelsDark();        // v391: the waterfall from black, the trace from the bottom
            OnPreampChanged(pAgPreamp->checkedAction());
            // a smooth start (v319): ATT Auto (when on) from the most attenuation, -31 dB, and Auto
            // RF (when on) from the lowest RF - the automatics then bring them to their targets
            // (ATT: up to 6 dB a step of ~200 ms, RF: up to 3 dB a step of 500 ms); not without a
            // learned K (Auto RF would not move: the receiver would stay quiet) nor in FreeDV
            // (no Auto RF there)
            if(attAuto)
            {
                autoAttFlush(false);
                autoMoving = false;
                autoLowBlock = false;
                autoLastStep = 0;
                autoN = 0;
                autoAttApply(-31);
            }
            if(pOpt->chbQAgcAutoRf->isChecked() && rfKValid && dspRx()->SdrMode != FDV)
            {
                // v336: the AGC starts at a gain of 40 dB (was the RF minimum: 0 dB with the max
                // gain at 60), the automatic takes it from there
                OptBands[CurrentBandIndex].RfGain = qBound((int)RF_ATT_MIN, 40 - pOpt->sbQAgcMax->value(), 0);
                applyRfGain();
                rfMoving = true;
                rfN = 0;
            }
            int Mode = pModeBut->checkedId();
            if((Mode == CWL) || (Mode == CWU) || (Mode == DIGL) || (Mode == DIGU) || (Mode == FDV) || pOpt->ui.chbVacEnable->isChecked())
            {
                pVoiceRec->Stop();
                ui->pbVoicePlay->setEnabled(false);
                ui->pbVoiceRec->setEnabled(false);
            }
            else
            {
                ui->pbVoicePlay->setEnabled(true);
                ui->pbVoiceRec->setEnabled(true);
            }
            setUpdateTime(pGraph->pGl->getFps());
        }
        else
        {
StopSun1:
            isStarted = false;
            qDebug() << "MicronSDR: OnStart(false).";
            pOpt->ui.cbSdrType->setEnabled(true);
            if(UpdatesTimerID)
                killTimer(UpdatesTimerID);
            pGraph->pGl->Stop();
            pGraph->pGl->setAdcClip(false);
            UpdatesTimerID = 0;
            if(pMem->isPlay())
            {
                setLockIsPlay(false);
                pMem->Stop();
            }
            pPaVac->stop();
            pVac->close();
            pDsp->SetRx1Osc(-SaveFilter);
            pSdrCtrl->Stop();
            // v397: the power button off releases the device: FT_SetBitMode(0xFF, 0) (the FIFO mode
            // reset) and FT_Close (MicronTrx::close); the next Start opens it as the first one
            pSdrCtrl->closeDevice();
            txForceRx();
            OnMox(RX);
            ui->pbEqRx->setChecked(true);
            ui->pbStart->setChecked(false);
            ui->pbMox->setChecked(false);
            ui->pbTone->setChecked(false);
            setLock(LOCK_MOX | LOCK_TONE | LOCK_VOICE | LOCK_DDS | LOCK_BAND);
            setSunSDRState(QString());     // the title and the line next to Start: the version only
            updatePwrSwr();
            remoteEnded();
        }
        if(pbRemote && !pSdrCtrl->remoteWanted())
            pbRemote->setEnabled(!isStarted);  // the USB transceiver started: no remote now
    }
}

void MicronSDR::ForceStop()
{
    if(ui->pbStart->isChecked())
        OnStart(false);
}

void MicronSDR::OnSetPolyphase(int Status)
{
    pDsp->SetSpectrumPolyphase((bool)Status);
    pOpt->ui.chbPoliphase->setChecked((bool)Status);
}

void MicronSDR::onXvAntSwitch(int num)
{
    if(ui->pbStart->isChecked())
    {
        if(ui->pbMox->isChecked())
            pSdrCtrl->setXvAnt(pOpt->ui.cbXvtrxAntTx->currentIndex());
        else
            pSdrCtrl->setXvAnt(pOpt->ui.cbXvtrxAntRx->currentIndex());
    }
}

void MicronSDR::OnMox(bool Tx)
{
    if(!ui->pbMox->isEnabled())
    {
        ui->pbMox->setChecked(false);
        return;
    }
    if(!ui->pbStart->isChecked())
    {
        ui->pbMox->setChecked(false);
        return;
    }
    if(ui->pbMute->isChecked())
        return;

    if(TrxMode == (TRXMODE)Tx)
        return;

    if(Tx)
    {
        // no transmission outside the amateur bands (VFO A or, with Split, VFO B)
        if(!txAnywhere() && hamBandOf(txFreqNow()) < 0)
        {
            ui->pbMox->setChecked(false);
            return;
        }
        // the transmitter takes the settings of the receiver it is on: that receiver becomes
        // the active one for the transmission (the controls and the TX processing are its)
        int tr = txReceiver();
        txFocusBefore = -1;
        if(tr != rxFocus)
        {
            txFocusBefore = rxFocus;
            setRxFocus(tr);
        }
        txOnRx2 = (tr == 1);
        dspTx()->SetMode((SDRMODE)pModeBut->checkedId());     // the mode of the TX receiver
        SetTxFilter();
        if(pModeBut->checkedId() == FDV && pFdv->load())
            pFdv->txStart();            // FreeDV: the microphone goes through the modem
        monitorFilter(true);            // DUP off: MON demodulation for the TX mode
    }

    pGraph->pGl->SetTRxMode((TRXMODE)Tx);
    // ExControl(CurrentBandIndex, (TRXMODE)Tx);   // no external control on Micron
    ui->pbMox->setChecked(Tx);
    if(!Tx)
    {
        if(pFdv->txOn() && !fdvTailing)
            pFdv->txStop();             // ended otherwise (Stop, ...): no time for the end of the over
        fdvTailing = false;
        // back to receive (set before TrxMode, which switches the audio thread). DUP off: the
        // receivers wait (not fed, silence) until the device reports the end of its TX (UCP 42 =
        // 0: relay back, hang over) + 10 ms, at most 300 ms; then a 5 ms fade-in
        bool dup = ui->pbDup->isChecked();
        int sr = pOpt->getSampleRate();
        rxMuteLeft = 0;
        rxRampLen = sr / 200;
        rxRampPos = dup ? rxRampLen : 0;
        rxGuardLen = sr / 100;
        rxWaitLeft = dup ? 0 : (sr * 3) / 10;
        rxZeroLeft = 0;
        // the sound still in the pipeline when the receivers start again (the receiver filters
        // + AGC look-ahead, and the audio buffer) is not the new reception: muted for exactly
        // that time, so it takes no extra time
        rxLatencyLen = rxPipeSamples(sr) + pOpt->ui.cbPaBufferSize->currentText().toInt();
    }
    else
    {
        // start of the TX, DUP off: the receiving DSPs get zeros for twice their delay (their old
        // sound is pushed out; the AGC holds its gain over this short time - hang), then nothing
        // until the end of the TX: their AGC stays frozen
        rxWaitLeft = 0;
        rxZeroLeft = ui->pbDup->isChecked() ? 0 : 2 * rxPipeSamples(pOpt->getSampleRate())
                                                  + pOpt->ui.cbPaBufferSize->currentText().toInt();
    }
    TrxMode = (TRXMODE)Tx;
    updatePwrSwr();                     // bright in TX, dim in RX
    if(Tx)
    {
        // the TX spectrum starts clean: no IQ of the last transmission (it showed the old signal,
        // e.g. the two tones, as a burst at the start), its averages and peak line from new
        memset(txSpecRe, 0, sizeof(txSpecRe));
        memset(txSpecIm, 0, sizeof(txSpecIm));
        pGraph->pGl->resetTxSpectrum();
        ui->sbVarLowFreq->setEnabled(false);
        ui->sbVarHighFreq->setEnabled(false);
        cntSwitchRxTx = 0;
        OnGate(ui->slGate->value());
        OnComp(ui->slComp->value());
        ui->pbMute->setEnabled(false);
        if(pFdvPanel)
            pFdvPanel->setTx(true);         // the free text is not changed while it is sent
        if(pPs)
            pPs->setTransmitting(true, cwModeSent);     // PureSignal: RX0 on the TX frequency
        OnDrive(ui->slDrive->value());
        SetSdrTrx(TX);
        if(dspTxOpened)
            pDspTx->SetTrx(TX);         // the receiving DSPs never go to TX
        QPoint band;
        switch(pModeBut->checkedId())
        {
        case LSB:
            band.setX(-pOpt->ui.sbTxOutFilterFreqSsb->value());
            band.setY(-pOpt->ui.sbTxInFilterFreqSsb->value());
            dspTx()->SetTxOsc(0.0);
            break;
        case DIGL:
            band.setX(-pOpt->ui.sbTxOutFilterFreqDig->value());
            band.setY(-pOpt->ui.sbTxInFilterFreqDig->value());
            dspTx()->SetTxOsc(0.0);
            break;
        case USB:
            band.setX(pOpt->ui.sbTxInFilterFreqSsb->value());
            band.setY(pOpt->ui.sbTxOutFilterFreqSsb->value());
            dspTx()->SetTxOsc(0.0);
            break;
        case DIGU:
            band.setX(pOpt->ui.sbTxInFilterFreqDig->value());
            band.setY(pOpt->ui.sbTxOutFilterFreqDig->value());
            dspTx()->SetTxOsc(0.0);
            break;
        case DSB:
        case AM:
        case SAM:
            band.setX(-pOpt->ui.sbTxOutFilterFreqAm->value());
            band.setY(pOpt->ui.sbTxOutFilterFreqAm->value());
            dspTx()->SetTxOsc(0.0);       // Micron TX0 at the carrier itself (SunSDR: -12 kHz, TX-LINKS 7)
            break;
        case FMN:
            band.setX(-pOpt->ui.sbTxOutFilterFreqFmn->value());
            band.setY(pOpt->ui.sbTxOutFilterFreqFmn->value());
            dspTx()->SetTxOsc(0.0);       // Micron TX0 at the carrier itself (SunSDR: -12 kHz, TX-LINKS 7)
            break;
        case CWU:
            band.setX(0);
            band.setY(1);
            break;                  // CW: keyed by the device, no TX IQ
        case CWL:
            band.setX(0);
            band.setY(-1);
            break;                  // CW: keyed by the device, no TX IQ
        case FDV:               // FreeDV: the band of its mode (the shade while transmitting)
        {
            int lo, hi;
            fdvTxBand(&lo, &hi);
            band.setX(lo);
            band.setY(hi);
            dspTx()->SetTxOsc(0.0);
            break;
        }
        case DRM:
            band.setY(5000.0);
            band.setX(-5000.0);
            dspTx()->SetTxOsc(0.0);
            break;
        default:
            break;
        }
        setLock(LOCK_MODE | LOCK_BAND | LOCK_FILTER | LOCK_RIT | LOCK_DDS | LOCK_FILTER_BAND | LOCK_SPLIT | LOCK_PREAMP);
        if(pModeBut->checkedId() != FDV)
            ui->pbEqTx->setChecked(true);           // FreeDV: no TX EQ
        ui->pbPreamp->setEnabled(false);
        pGraph->pGl->GetBandFilter(RxFilterBandLow, RxFilterBandHigh);
        pGraph->pGl->SetBandFilter(band.x(), band.y());
        SetTxFilter();
        tmpMicScale = DbToValMic(ui->slMic->value());
        OnMic(ui->slMic->value());
#ifdef Q_OS_WIN
        pPanel->onMox(Tx);
#endif
        ui->swVolume->setCurrentIndex(1);   // during TX the volume slider is the TX (monitor) volume
        onXvAntSwitch(0);
        pVoiceRec->setTrxMode(true);
        OnDspEq(true);
    }
    else
    {
        ui->sbVarLowFreq->setEnabled(true);
        ui->sbVarHighFreq->setEnabled(true);
        cntSwitchTxRx = 0;
        OnCpdr(ui->slCpdr->value());
        ui->pbMute->setEnabled(true);
        if(pFdvPanel)
            pFdvPanel->setTx(false);
        if(pPs)
            pPs->setTransmitting(false, false);
        MicScale = 0.0;
        SetSdrTrx(RX);
        if(txModeNow() == FDV)
            SetTxFilter();              // FreeDV: the TX shade goes (shown only while transmitting)
        pDsp->SetTrx(RX);
        pDsp->SetRx1Osc(-pGraph->pGl->GetFilter());
        pGraph->pGl->SpectrumEnable(true);
        ui->pbMox->setChecked(false);
        ChangeTxInputSignal(RADIO);     // the TX input: microphone again (after TONE / 2 TONE)
        twoToneOn = false;
        pOpt->ui.pb2Tone->setChecked(false);
        StateTone = false;
        pSdrCtrl->setCwKey(cwModeSent && (comKey || macroKey.load()));   // TONE in CW: the key up
        ui->pbPreamp->setEnabled(true);
        pGraph->pGl->SetLockBandFilter(false);
        pGraph->pGl->SetLockFilter(false);
        if(!pMem->isWavPlay())
            pGraph->pGl->SetLockGrid(false);
        setLock(LOCK_DIDABLE);
        ui->pbEqRx->setChecked(true);
        ui->pbTone->setChecked(false);
        pGraph->pGl->SpectrumEnable(true);
#ifdef Q_OS_WIN
        pPanel->onMox(Tx);
#endif
        ui->swVolume->setCurrentIndex(0);
        onXvAntSwitch(0);
        pVoiceRec->setTrxMode(false);
    }
    OnEqModeChanged(Tx);
    pSmeter->SetTx(Tx);
    pGraph->pGl->SetTRxMode((TRXMODE)Tx);
    if(Tx)
    {
        txSpectrumView(true);           // DUP off: the panorama on the TX spectrum
        if(!txSpectrumShown())
            pGraph->pGl->txDupLevelsOn();   // the receiver band scope in TX: the fixed floor
    }
    if(!Tx)
    {
        txSpectrumView(false);
        monitorFilter(false);
        txOnRx2 = false;
        if(txFocusBefore >= 0)
        {
            setRxFocus(txFocusBefore);
            txFocusBefore = -1;
        }
        // TONE / 2 TONE ended (also by the device, Stop, ...): the old mode back, last of all
        testModeRestore();
    }
}

// ---- Transmission start/stop (Micron-TRX). Requests: the PC (MOX or TONE pressed) and the
// device (UCP 42 = 1: its own PTT / foot switch). Who started it decides:
//  - PC: UCP 45 = 1 is sent; the UCP 42 echo of our own PTT is ignored; MOX/TONE off ends it
//    (UCP 45 = 0) and a UCP 42 still high after that (relay hang) is ignored until it drops.
//  - device: no UCP 45 (else the transmission would never end); it ends when UCP 42 drops;
//    MOX/TONE presses meanwhile are ignored.
// CW (CWL/CWU) is not transmitted yet (UCP 46 stays 0).
// MOX pressed / released (the button or the PTT line of the secondary key)
void MicronSDR::onMoxClicked(bool on)
{
    // MOX released by hand while FTX transmits: its transmission ends, Enable TX off
    if(!on && ftTxOn)
    {
        if(ftRemoteTx())
            pSdrCtrl->remoteCommand("ftx_tx:off;");     // remote: the transmitter of the server
        ftTxOn = false;
        if(ftJs8)
            pJs8Panel->txAborted();
        else
            pFtPanel->txAborted();
    }
    // MOX released by hand while a CW macro goes out: the macro stops (the panel ends the TX)
    if(!on && pCwSnd && pCwSnd->busy())
    {
        macroMox = true;
        pCwPanel->stop();
        return;
    }
    // MOX released by hand during 2 TONE: the two tones off too
    if(!on && twoToneOn)
    {
        onTwoTone(false);
        return;
    }
    // MOX released by hand during TONE: TONE goes off too (the transmission ends)
    if(!on && ui->pbTone->isChecked())
    {
        ui->pbTone->setChecked(false);
        OnTune();                       // the tone off and txPcRequest()
        return;
    }
    txPcRequest();
}

// ATT / LNA compensation, dB: the level at the antenna = the level at the ADC + this - the
// attenuation added back, the LNA gain (LNA level of Options -> Calibration) taken off; 0 when
// the compensation is off. The attenuator / LNA the device uses now (S-meter: switched when its
// samples have passed the receiver DSP, see attStateTick; the panorama: per frame)
float MicronSDR::attCompDb()
{
    return smComp;
}

// 2 TONE (Options -> TX/RX -> Signal generator): MOX + the two-tone test signal (700 + 1900 Hz)
// into the TX DSP instead of the microphone, like TONE; the power is the Drive. Not in CW (no
// TX IQ) and not while TONE or another transmission runs.
void MicronSDR::onTwoTone(bool on)
{
    if(on)
    {
        if(twoToneOn)
            return;
        if(isCwNow() || ui->pbTone->isChecked() || TrxMode == TX || !ui->pbMox->isEnabled())
        {
            pOpt->ui.pb2Tone->setChecked(false);
            return;
        }
        testModeEnter();                // USB for the test, the old mode back after it
        ChangeTxInputSignal(SINE_TWO_TONE);
        twoToneOn = true;
        ui->pbMox->setChecked(true);
        txPcRequest();
        if(TrxMode != TX)               // not allowed (band, not started, ...)
        {
            twoToneOn = false;
            ChangeTxInputSignal(RADIO);
            ui->pbMox->setChecked(false);
            pOpt->ui.pb2Tone->setChecked(false);
            testModeRestore();
            return;
        }
        pOpt->ui.pb2Tone->setChecked(true);
    }
    else
    {
        if(!twoToneOn)
        {
            pOpt->ui.pb2Tone->setChecked(false);
            return;
        }
        twoToneOn = false;
        ui->pbMox->setChecked(false);
        txPcRequest();                  // the transmission ends (OnMox(false): microphone again)
        ChangeTxInputSignal(RADIO);
        pOpt->ui.pb2Tone->setChecked(false);
        testModeRestore();
    }
}

// TONE / 2 TONE: the transmitting receiver goes to USB for the test (in RX, before the PTT:
// the mode buttons are locked in TX); testModeRestore() gives back the old mode (and the RX focus)
void MicronSDR::testModeEnter()
{
    if(testSavedMode >= 0 || TrxMode == TX)
        return;
    int r = txReceiver();
    int f = rxFocus;
    if(r != rxFocus)
        setRxFocus(r);
    int m = pModeBut->checkedId();
    if(m == USB || m < 0)
    {
        if(rxFocus != f)
            setRxFocus(f);
        return;
    }
    testSavedMode = m;
    testSavedFocus = f;
    OnChangeMode(USB);
    syncCwMode();                       // CW -> USB: the device leaves the CW mode before the PTT
}

void MicronSDR::testModeRestore()
{
    if(testSavedMode < 0 || TrxMode == TX)
        return;
    int m = testSavedMode;
    int f = testSavedFocus;
    testSavedMode = -1;
    testSavedFocus = -1;
    int r = txReceiver();
    if(r != rxFocus)
        setRxFocus(r);
    OnChangeMode(m);
    if(f >= 0 && f != rxFocus)
        setRxFocus(f);
    syncCwMode();
}

// CW mode of the device (UCP 46) follows the TX mode; the PC key (UCP 47) only in CW
void MicronSDR::syncCwMode()
{
    bool cw = isCwNow();
    if(cw != cwModeSent)
    {
        cwModeSent = cw;
        if(!cw && pCwSnd)
            pCwSnd->abort();            // the CW messages: CW only
        pSdrCtrl->setCwMode(cw);
        pSdrCtrl->setCwKey(cw && (comKey || macroKey.load()));
    }
}

// The CW messages panel: may it send now? "" - yes; else the reason (shown in the panel)
QString MicronSDR::cwSendBlock()
{
    if(!ui->pbStart->isChecked() || !isStarted)
        return "Press Start first";
    if(!isCwNow() || !cwModeSent)
        return "CW only: switch to CWL or CWU";
    if(StateTone)
        return "TONE is on";
    return QString();
}

bool MicronSDR::isCwNow()
{
    int m = txModeNow();
    return m == CWL || m == CWU;
}

// Secondary key (COM port of an external program), PTT line: presses / releases MOX - CW only
void MicronSDR::onComPtt(bool on)
{
    if(!isCwNow() || !ui->pbMox->isEnabled())
        return;
    if(ui->pbMox->isChecked() == on)
        return;
    ui->pbMox->setChecked(on);
    onMoxClicked(on);
}

// Secondary key KEY line (or the CAT key): the CW key of the PC, UCP 47 - CW only; the device
// keys the transmitter itself (TX delay, hang time)
void MicronSDR::onComKey(bool on)
{
    comKey = on;
    pSdrCtrl->setCwKey(isCwNow() && (comKey || macroKey.load() || (StateTone && TrxMode == TX)));
}

void MicronSDR::txPcRequest()
{
    txPcReq = ui->pbMox->isChecked() || ui->pbTone->isChecked();
    txUpdate();
}

void MicronSDR::onDevicePtt(bool on)
{
    txDevPtt = on;
    if(!on)
        txDevIgnore = false;            // our own PTT echo is over
    txUpdate();
}

void MicronSDR::txUpdate()
{
    if(txBusy)
        return;
    txBusy = true;
    switch(txInitiator)
    {
    case TX_BY_NONE:
        if(txPcReq)
        {
            if(txStartAllowed() && ensureDspTx())
            {
                txInitiator = TX_BY_PC;
                OnMox(true);            // TX0 on (SCP) and the TX stream first ...
                if(TrxMode != TX)       // refused (band, not started, ...)
                    txInitiator = TX_BY_NONE;
                else
                {
                    txDevIgnore = true;
                    pSdrCtrl->setPcPtt(true);   // ... then the PTT (UCP 45)
                }
            }
            if(txInitiator == TX_BY_NONE)
            {
                txPcReq = false;
                ui->pbMox->setChecked(false);
                ui->pbTone->setChecked(false);
            }
        }
        else if(txDevPtt && !txDevIgnore)
        {
            if(txStartAllowed() && ensureDspTx())
            {
                txInitiator = TX_BY_DEVICE;
                OnMox(true);
                if(TrxMode != TX)
                    txInitiator = TX_BY_NONE;
            }
            if(txInitiator == TX_BY_NONE)
                txDevIgnore = true;     // refused: wait for the device PTT to drop
        }
        break;
    case TX_BY_PC:
        if(txPcReq && fdvTailing)
        {
            // PTT again during the end of the over: a new over
            fdvTailing = false;
            fdvTailTimer->stop();
            pFdv->txStart();
        }
        if(!txPcReq && fdvTailWait())
            break;                      // FreeDV: the end of the over is still being sent
        if(!txPcReq)
        {
            pSdrCtrl->setPcPtt(false);
            txInitiator = TX_BY_NONE;
            txDevIgnore = txDevPtt;     // the relay may still be on: not a device request
            OnMox(false);
        }
        break;
    case TX_BY_DEVICE:
        // FreeDV: the device PTT released - the PC PTT (UCP 45) holds the transmitter until the
        // end of the over has gone out (then our own PTT echo is ignored until it drops)
        if(!txDevPtt && !fdvTailing && pFdv->txOn() && !fdvHoldPtt)
        {
            fdvHoldPtt = true;
            txDevIgnore = true;
            pSdrCtrl->setPcPtt(true);
        }
        if(!txDevPtt || fdvTailing)
        {
            if(fdvTailWait())
                break;                      // the end of the over is still being sent
            if(fdvHoldPtt)
            {
                fdvHoldPtt = false;
                pSdrCtrl->setPcPtt(false);
                txDevIgnore = true;         // the relay may still be on: not a device request
            }
            txInitiator = TX_BY_NONE;
            txPcReq = false;
            OnMox(false);
        }
        else
            ui->pbMox->setChecked(true);    // MOX presses do nothing while the device transmits
        break;
    }
    txBusy = false;
}

// Conditions for a transmission start (more will come)
bool MicronSDR::txStartAllowed()
{
    if(pSdrCtrl->isRemote())
    {
        // the remote mode: the master password (or a server without one) gives the transmitter
        if(!pSdrCtrl->remoteTxAllowed())
            setSunSDRState(pSdrCtrl->remoteStatus() + "   - TX needs the master password");
        return pSdrCtrl->remoteTxAllowed();
    }
    return devHasTx();                  // SDR-Micron: a receiver
}

// ---- the remote mode (micron-server) ------------------------------------------------------------

// The icon: two small screens joined by a cable (a remote connection)
static QIcon remoteIcon(const QColor &c)
{
    QPixmap pm(36, 20);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    QPen pen(c, 1.6);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    // the left screen and its foot
    p.drawRoundedRect(QRectF(2.5, 3.5, 11, 8), 1.2, 1.2);
    p.drawLine(QPointF(8, 11.5), QPointF(8, 14.5));
    p.drawLine(QPointF(5, 14.5), QPointF(11, 14.5));
    // the right screen and its foot
    p.drawRoundedRect(QRectF(22.5, 3.5, 11, 8), 1.2, 1.2);
    p.drawLine(QPointF(28, 11.5), QPointF(28, 14.5));
    p.drawLine(QPointF(25, 14.5), QPointF(31, 14.5));
    // the link between them, dashed
    QPen dash(c, 1.4, Qt::DashLine);
    p.setPen(dash);
    p.drawLine(QPointF(8, 17.5), QPointF(28, 17.5));
    p.setPen(pen);
    p.drawLine(QPointF(8, 14.5), QPointF(8, 17.5));
    p.drawLine(QPointF(28, 14.5), QPointF(28, 17.5));
    return QIcon(pm);
}

void MicronSDR::initRemoteButton()
{
    // the version next to Start (the .ui keeps an old one)
    ui->label_5->setTextFormat(Qt::PlainText);
    ui->label_5->setText("  MicronSDR " MICRON_BUILD "   ");
    pbRemote = new QPushButton(ui->pbStart->parentWidget());
    pbRemote->setObjectName("pbRemote");
    pbRemote->setCheckable(true);
    pbRemote->setFixedSize(42, 20);
    pbRemote->setIconSize(QSize(36, 20));
    // the picture white (as the other buttons of the bar); on: the background orange
    QIcon ic = remoteIcon(QColor(235, 235, 235));
    ic.addPixmap(remoteIcon(QColor(255, 255, 255)).pixmap(36, 20), QIcon::Normal, QIcon::On);
    ic.addPixmap(remoteIcon(QColor(110, 110, 110)).pixmap(36, 20), QIcon::Disabled, QIcon::Off);
    pbRemote->setIcon(ic);
    pbRemote->setToolTip(tr("Remote transceiver: connect to a micron-server on this computer, in the "
                            "local network or elsewhere, and work with its transceiver (on / off)"));
    pbRemote->setStyleSheet(
        "QPushButton#pbRemote{border:1px solid rgb(0,0,0);background-color:rgba(255,255,255,0);}"
        // off: grey under the mouse, as Start
        "QPushButton#pbRemote:hover{background-color:qlineargradient(spread:pad,x1:0,y1:1,x2:0,y2:0,"
        "stop:0 rgba(109,109,109,255),stop:1 rgba(194,194,194,255));}"
        "QPushButton#pbRemote:checked,QPushButton#pbRemote:checked:hover,QPushButton#pbRemote:pressed{background-color:qlineargradient(spread:pad,"
        "x1:0,y1:0,x2:0,y2:1,stop:0 rgba(170,85,0,255),stop:0.69 rgba(210,110,10,255),stop:1 rgba(255,150,30,255));}"
        "QPushButton#pbRemote:disabled{border:1px solid rgb(0,0,0);background-color:rgba(255,255,255,0);}");
    ui->horizontalLayout_3->insertWidget(ui->horizontalLayout_3->indexOf(ui->pbStart) + 1, pbRemote);
    connect(pbRemote, &QPushButton::clicked, this, [this](bool on) { onRemoteClicked(on); });
    // the server ended our transmission (watchdog, no right): MOX / TONE off here too
    connect(pSdrCtrl->pTrx, &MicronTrx::remoteTxOff, this, [this](QString why) {
        if(ui->pbTone->isChecked())
            ui->pbTone->click();
        if(ui->pbMox->isChecked())
        {
            ui->pbMox->setChecked(false);
            onMoxClicked(false);
        }
        setSunSDRState(pSdrCtrl->remoteStatus() + "   TX off: " + why);
    }, Qt::QueuedConnection);
    // the FTX transmitter of the server: refused (not the next period, not a valid message, the
    // transmitter busy) - the FTX window lets it go
    connect(pSdrCtrl->pTrx, &MicronTrx::remoteFtx, this, [this](QString name, QStringList a) {
        if(name != "ftx_txerr" || !ftTxOn || !ftRemoteTx())
            return;
        const QString why = "server: " + a.join(", ");
        ftTxOn = false;
        pFtPanel->txAborted();
        pFtPanel->txNote(why);
        qDebug().noquote() << "FT: remote TX refused," << why;
    }, Qt::QueuedConnection);
    // the CW macros of the server: their busy state for the CW messages panel
    connect(pSdrCtrl->pTrx, &MicronTrx::remoteCwBusy, this, [this](bool on) {
        if(pCwSnd)
            pCwSnd->setRemoteBusy(on);
    }, Qt::QueuedConnection);
    // a public server: a viewer follows the controller; the controller tells its state
    connect(pSdrCtrl->pTrx, &MicronTrx::remoteFollow, this, &MicronSDR::remoteFollow, Qt::QueuedConnection);
    QTimer *remoteStateTimer = new QTimer(this);
    connect(remoteStateTimer, &QTimer::timeout, this, &MicronSDR::remoteStateOut);
    remoteStateTimer->start(100);
    remoteTimer = new QTimer(this);
    connect(remoteTimer, &QTimer::timeout, this, [this]() {
        int &lastAccess = remoteLastAccess;
        if(pSdrCtrl->isRemote())
        {
            // the access of a public server changes: a viewer controls now (our settings to the
            // server again), the owner took the control, the master password gave TX
            const int acc = pSdrCtrl->remoteAccess();
            if(acc != lastAccess)
            {
                if(lastAccess == 2 && acc != 2)
                {
                    pSdrCtrl->remoteResync();
                    pDsp->remoteSync();
                    if(pDspTx)
                        pDspTx->remoteTxSync();
                }
                ui->pbMox->setEnabled(acc == 1);
                ui->pbTone->setEnabled(acc == 1);
                lastAccess = acc;
            }
            else if(acc != 1 && (ui->pbMox->isEnabled() || ui->pbTone->isEnabled()))
            {
                ui->pbMox->setEnabled(false);   // (a band change lights them again)
                ui->pbTone->setEnabled(false);
            }
            setSunSDRState(pSdrCtrl->remoteStatus());
            if(statusBar)
                statusBar->setNet(true, pSdrCtrl->remoteRxRate(), pSdrCtrl->remoteTxRate(), pSdrCtrl->remoteRtt());
        }
    });
}

// ---- the remote mode, a public server (micron-server PROTOCOL.md, "Connecting") ----

// The controller (not a viewer): its VFO (the signal frequency, as TCI tells it), its receiver
// filter (the server's units: in CW around the pitch) and the pitch to the server for the viewers;
// the mode goes already (DspUnit::remoteTxSync). Sent when changed, 10 times a second at most.
void MicronSDR::remoteStateOut()
{
    if(!pSdrCtrl->isRemote() || pSdrCtrl->remoteAccess() == 2)
    {
        remoteOutVfo.clear();           // all again once this one controls
        remoteOutFilt.clear();
        remoteOutPitch.clear();
        remoteOutMode = -1;
        return;
    }
    const int mode = pModeBut->checkedId();
    const int pitch = OptBands[CurrentBandIndex].Pitch;
    qint64 vfo = (qint64)pGraph->pGl->GetDDSFreq() + pGraph->pGl->GetFilter();
    if(rxFocus == 0)
        vfo += pGraph->pGl->GetPitch();
    double lo = RxFilterLow, hi = RxFilterHigh;
    if(mode == CWU)
    {
        lo -= pitch;
        hi -= pitch;
    }
    else if(mode == CWL)
    {
        const double l = -hi - pitch, h = -lo - pitch;
        lo = l;
        hi = h;
    }
    QString out;
    const QString v = QString("vfo:0,0,%1;").arg(vfo);
    if(v != remoteOutVfo)
        out += remoteOutVfo = v;
    const QString p = QString("cw_pitch:%1;").arg(pitch);
    if(p != remoteOutPitch)
        out += remoteOutPitch = p;
    // (the server puts the default filter of a new mode: ours again after a mode change)
    const QString f = QString("rx_filter_band:0,%1,%2;").arg(qRound(lo)).arg(qRound(hi));
    if(f != remoteOutFilt || mode != remoteOutMode)
        out += remoteOutFilt = f;
    remoteOutMode = mode;
    if(!out.isEmpty())
        pSdrCtrl->remoteCommand(out);
}

// A viewer: the state the controller set, shown here (its commands to the server stay here:
// RemoteLink sends a viewer's view of the band scope and its streams only)
void MicronSDR::remoteFollow(const QString &name, const QStringList &a)
{
    if(!pSdrCtrl->isRemote() || pSdrCtrl->remoteAccess() != 2 || TrxMode == TX || ftOn)
        return;
    if(name == "modulation")
    {
        const QString m = a.value(a.size() - 1).toLower();
        const int mode = m == "lsb" ? LSB : m == "usb" ? USB : (m == "cw" || m == "cwu") ? CWU : m == "cwl" ? CWL :
                         m == "am" ? AM : m == "fm" ? FMN : m == "digu" ? DIGU : m == "digl" ? DIGL : -1;
        if(mode >= 0 && mode != pModeBut->checkedId() && pModeBut->button(mode) && pModeBut->button(mode)->isEnabled())
        {
            if(rxFocus != 0)
                setRxFocus(0);
            OnChangeMode(mode);
        }
    }
    else if(name == "vfo")
    {
        const qint64 f = a.value(a.size() - 1).toLongLong();
        if(f > 0 && f < 2000000000)
        {
            if(rxFocus != 0)
                setRxFocus(0);
            const qint64 dial = f - pGraph->pGl->GetPitch();
            if(dial != (qint64)pGraph->pGl->GetDDSFreq() + pGraph->pGl->GetFilter())
                OnChangeStationFreq((int)dial);
        }
    }
    else if(name == "rx_filter_band" && a.size() >= 3)
    {
        const int mode = pModeBut->checkedId();
        const int pitch = OptBands[CurrentBandIndex].Pitch;
        int lo = a.value(1).toInt(), hi = a.value(2).toInt();
        if(mode == CWU)
        {
            lo += pitch;
            hi += pitch;
        }
        else if(mode == CWL)
        {
            const int l = -(hi + pitch), h = -(lo + pitch);
            lo = l;
            hi = h;
        }
        if(hi > lo && mode != FDV && pFiltBut->button(8) && (lo != qRound(RxFilterLow) || hi != qRound(RxFilterHigh)))
        {
            OPT_BAND &b = OptBands[CurrentBandIndex];
            b.Mode[b.CurrentModeIndex].VarFilterL = lo;
            b.Mode[b.CurrentModeIndex].VarFilterH = hi;
            OnChangeFilter(8);
        }
    }
    else if(name == "micron_att")
    {
        cmdAtt = qBound(0, a.value(0).toInt(), 31);
        cmdMs = MicronTrx::monoMs();
        attButtonText();
    }
    else if(name == "micron_lna")
        setLna(a.value(0).toLower() == "true");
}

void MicronSDR::onRemoteClicked(bool on)
{
    if(!on)
    {
        if(ui->pbStart->isChecked())
            OnStart(false);             // remoteEnded() puts everything back
        else
            remoteEnded();
        return;
    }
    if(ui->pbStart->isChecked())
    {
        pbRemote->setChecked(false);    // the USB transceiver works now
        return;
    }
    RemoteDialog dlg(this);
    if(dlg.exec() != QDialog::Accepted)
    {
        pbRemote->setChecked(false);
        return;
    }
    qDebug().noquote() << "MicronSDR: remote start," << dlg.host() + ":" + QString::number(dlg.port());
    if(!remoteCodecSaved)
    {
        remoteCodecMic = pOpt->chbCodecMic->isChecked();
        remoteCodecSpk = pOpt->chbCodecSpk->isChecked();
        remoteCodecSaved = true;
    }
    pOpt->chbCodecMic->setChecked(false);  // (applyCodec: the sound card microphone / speakers)
    pOpt->chbCodecSpk->setChecked(false);
    pOpt->chbCodecMic->setEnabled(false);
    pOpt->chbCodecSpk->setEnabled(false);
    pSdrCtrl->setRemoteQuality(pGraph->pGl->pPanOpt->cbRemoteQuality->currentIndex());
    pSdrCtrl->setRemote(dlg.host(), dlg.port(), dlg.password());
    RemoteDsp::owner = pDsp;            // the receiver: its settings go to the server
    OnStart(true);
    if(!isStarted || !pSdrCtrl->isRemote())
    {
        if(isStarted)
            OnStart(false);
        remoteEnded();
        return;
    }
    RemoteDsp::active = true;           // the DspUnit passes the audio of the server through
    pDsp->remoteSync();                 // its demodulation, filter and AGC to the server
    if(pDspTx)
        pDspTx->remoteTxSync();         // the TXA in USB, the mode and the band to the server
    if(pCwSnd)
    {
        // the CW messages: the text to the server (it keys with its own timer)
        pCwSnd->remoteSend = [this](const QString &text, int wpm) {
            QString t = text;
            t.replace(';', ' ');
            pSdrCtrl->remoteCommand(QString("cw_macros_speed:%1;cw_macros:0,%2;").arg(wpm).arg(t));
        };
        pCwSnd->remoteAbort = [this]() { pSdrCtrl->remoteCommand("cw_macros_stop;"); };
    }
    pbRemote->setChecked(true);
    // Start belongs to the transceiver on the USB: it stays "on" for the program inside (the
    // checks of its state), but is not lit and does nothing - the orange button starts and stops
    ui->pbStart->setStyleSheet("QPushButton#pbStart:checked, QPushButton#pbStart:checked:hover,"
                               " QPushButton#pbStart:checked:disabled { border: 1px solid rgb(0, 0, 0);"
                               " background-color: rgba(255, 255, 255, 0); }");
    ui->pbStart->setEnabled(false);
    if(!pSdrCtrl->remoteTxAllowed())
    {
        ui->pbMox->setEnabled(false);   // the listening password: receiving only
        ui->pbTone->setEnabled(false);
    }
    remoteTimer->start(1000);
    setSunSDRState(pSdrCtrl->remoteStatus());
}

void MicronSDR::remoteEnded()
{
    if(remoteCodecSaved)
    {
        remoteCodecSaved = false;
        pOpt->chbCodecMic->setEnabled(true);
        pOpt->chbCodecSpk->setEnabled(true);
        pOpt->chbCodecMic->setChecked(remoteCodecMic);
        pOpt->chbCodecSpk->setChecked(remoteCodecSpk);
    }
    if(!pbRemote || !pSdrCtrl->remoteWanted())
        return;
    RemoteDsp::active = false;
    if(pDspTx)
        pDspTx->remoteTxRestore();      // the real mode and filter of the TXA again
    if(pCwSnd)
    {
        pCwSnd->remoteSend = nullptr;
        pCwSnd->remoteAbort = nullptr;
        pCwSnd->setRemoteBusy(false);
    }
    pSdrCtrl->clearRemote();
    remoteTimer->stop();
    if(statusBar)
        statusBar->setNet(false);
    pbRemote->setChecked(false);
    ui->pbStart->setStyleSheet(QString());     // its own look again (red when on)
    ui->pbStart->setEnabled(true);
    ui->pbMox->setEnabled(devHasTx());
    applyDeviceCaps();
    qDebug() << "MicronSDR: remote mode ended";
}

// Options -> SDR: 0 Micron-TRX (the transceiver), 1 SDR-Micron (the receiver)
bool MicronSDR::devHasTx() const
{
    return pOpt->ui.cbSdrType->currentIndex() != 1;
}

// the controls of the device chosen: SDR-Micron has no transmitter (every TX control disabled),
// no second receiver, no codec / speaker switch, no keyer; its panorama is its 192 kHz IQ (the zoom
// not wider than 192 kHz)
void MicronSDR::applyDeviceCaps()
{
    const bool tx = devHasTx();
    QList<QWidget *> w = { ui->pbMox, ui->pbTone, ui->pbMon, ui->slMonVol, ui->pbDup, ui->slDrive, ui->label_7,
                           ui->slMic, ui->lbMic, ui->pbComp, ui->slComp, ui->pbCpdr, ui->slCpdr, ui->pbGate, ui->slGate,
                           ui->pbEqTx, ui->slTxEq400, ui->slTxEq1k5, ui->slTxEq6k, ui->pbXitOn, ui->pbXitReset,
                           ui->pbSplit, ui->pbCwMacro, ui->pbVoicePlay, ui->pbSpk, ui->pbRx2, ui->pbLna };
    for(QWidget *x : { (QWidget *)pbPS, (QWidget *)pbCWM })
        if(x)
            w << x;
    if(!txLock)
    {
        txLock = new TxLockFilter(this);
        for(QWidget *x : w)
            x->installEventFilter(txLock);
    }
    txLock->locked = !tx;
    if(!tx)
    {
        // no LNA in the receiver: off (its frames have no LNA - with the button on, ATT Auto and
        // Auto RF took no frame as one of the commanded gain and never moved: ATT Auto stayed at
        // the 30 dB it started from)
        if(lnaOn || cmdLna)
            setLna(false);
        if(ui->pbMox->isChecked() || ui->pbTone->isChecked())
            txForceRx();
        if(ui->pbRx2->isChecked())
            ui->pbRx2->click();         // one receiver only
        if(volCodec)
            setVolTarget(false);        // no codec speaker
    }
    for(QWidget *x : w)
    {
        x->setEnabled(tx);
        // the style sheets keep the colours of a disabled control: dimmed so that it is seen
        if(!tx)
        {
            QGraphicsOpacityEffect *fx = new QGraphicsOpacityEffect(x);
            fx->setOpacity(0.3);
            x->setGraphicsEffect(fx);   // (the old one deleted)
        }
        else if(qobject_cast<QGraphicsOpacityEffect *>(x->graphicsEffect()))
            x->setGraphicsEffect(nullptr);
    }
    if(pOpt->gbCodec)
        pOpt->gbCodec->setEnabled(tx);
    if(pFtPanel)
        pFtPanel->setTxAllowed(tx);
    if(pJs8Panel)
        pJs8Panel->setTxAllowed(tx);
    pGraph->pGl->setDeviceSpanMax(tx ? 0.0 : 192000.0);    // SDR-Micron: its 192 kHz
    pOpt->ui.pbPluginConfig->setText("Config");
    qDebug() << "Device:" << (tx ? "Micron-TRX (transceiver)" : "SDR-Micron (receiver, no TX)");
}

// Options -> SDR -> Config: the configuration of the device chosen (Micron_TRX.cfg / Micron_RX.cfg
// next to the program): loaded (the program restarts); not there yet: the settings now saved as it
void MicronSDR::loadDeviceConfig()
{
    const int dev = pOpt->ui.cbSdrType->currentIndex() == 1 ? 1 : 0;
    const QString name = dev == 1 ? "Micron_RX.cfg" : "Micron_TRX.cfg";
    const QString devName = dev == 1 ? "SDR-Micron (receiver)" : "Micron-TRX (transceiver)";
    const QString file = QCoreApplication::applicationDirPath() + "/" + name;
    if(!QFile::exists(file))
    {
        if(QMessageBox::question(this, "Config", QString("There is no configuration of %1 yet (%2).\n\n"
                                 "Save the settings now as its configuration?").arg(devName, file),
                                 QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes) != QMessageBox::Yes)
            return;
        writeSettings();
        QString why;
        if(!ConfigFile::exportTo(file, &why))
        {
            QMessageBox::warning(this, "Config", why);
            return;
        }
        QSettings c(file, QSettings::IniFormat);
        c.setValue("Options/OptionsWindow/SDRPluginIndex", dev);    // (this device, whatever was saved)
        c.sync();
        QMessageBox::information(this, "Config", QString("The configuration of %1 is saved:\n%2\n\n"
                                 "Options -> Save As into this file keeps later changes in it.").arg(devName, file));
        return;
    }
    loadConfigAndRestart(file, QString("The settings of %1 will be loaded from\n%2\n\nThe program will restart. Continue?")
                               .arg(devName, file));
}

// Device stopped: everything back to receive
void MicronSDR::txForceRx()
{
    txPcReq = false;
    txDevPtt = false;
    txDevIgnore = false;
    txInitiator = TX_BY_NONE;
    pSdrCtrl->setPcPtt(false);
    ui->pbTone->setChecked(false);
    StateTone = false;
    if(pCwSnd)
        pCwSnd->abort();
    pSdrCtrl->setCwKey(false);
}

// Audio callback, transmitting: the DSP output is the TX IQ - to the device (TX0), the sound
// card gets silence. The RX0 resampler keeps running (its rate ratio is used for TX0).
void MicronSDR::sendTxIq(float *outL, float *outR, unsigned long n)
{
    static float dumI[8192], dumQ[8192], txI[8192], txQ[8192];
    if(n > 8192)
        return;
    pSdrCtrl->readRxIq(dumI, dumQ, (int)n);
    pSdrCtrl->readRx2Iq(dumI, dumQ, (int)n);
    for(unsigned long i = 0; i < n; i++)    // full scale: the power is set by UCP 37
    {
        txI[i] = outL[i];
        txQ[i] = outR[i];
    }
    pSdrCtrl->writeTxIq(txI, txQ, (int)n);
    memset(outL, 0, sizeof(float) * n);
    memset(outR, 0, sizeof(float) * n);
}

// Audio callback while transmitting.
//  1. TX source (microphone / generator / VAC) -> TX DSP (WDSP TXA) -> TX IQ -> device (TX0)
//  2. receivers: DUP on - they keep receiving (RX0 / RX1 as usual); DUP off - they get nothing
//     (their state stays), the TX IQ is demodulated directly for MON (monitorDemod)
//  3. MON: that sound to the sound card at the TX volume (monitor slider), else silence
void MicronSDR::txAudio(float *inL, float *inR, float *outL, float *outR, unsigned long n)
{
    static float txI[8192], txQ[8192], rxI[8192], rxQ[8192];
    if(cwModeSent && n <= 8192)
    {
        // CW: the device keys the transmitter, no TX IQ. DUP on: the receivers are heard; DUP
        // off: silence (the side tone comes from the device). The panorama: the band scope.
        if(!bSwapLineIn)
            pSdrCtrl->readRxIq(rxI, rxQ, (int)n);
        else
            pSdrCtrl->readRxIq(rxQ, rxI, (int)n);
        static float cL[8192], cR[8192];
        if(ui->pbDup->isChecked())
        {
            // the receivers at the monitor slider of each output (full slider = as before)
            pDsp->AudioCallback(rxI, rxQ, outL, outR, n);
            mixRx2(outL, outR, n);
            const float gc = DspMute ? 0.0f : codecMonGain.load(std::memory_order_relaxed) / 0.6f;
            const float gs = DspMute ? 0.0f : (float)MonVolume / 0.6f;
            for(unsigned long i = 0; i < n; i++)
            {
                cL[i] = outL[i] * gc;
                cR[i] = outR[i] * gc;
                outL[i] *= gs;
                outR[i] *= gs;
            }
        }
        else
        {
            rxTxIdle(n);                // the receivers: frozen (see rxTxIdle)
            memset(outL, 0, sizeof(float) * n);
            memset(outR, 0, sizeof(float) * n);
            memset(cL, 0, sizeof(float) * n);
            memset(cR, 0, sizeof(float) * n);
        }
        memset(inL, 0, sizeof(float) * n);
        memset(inR, 0, sizeof(float) * n);
        pDspTx->txIdle(n);              // CW: the transmitter DSP gets silence
        codecMicDrain(n);
        codecSpkOut(cL, cR, n, 1.0f);   // the codec speaker: its monitor volume
        return;
    }
    if(n > 8192 || !dspTxOpened)
    {
        memset(outL, 0, sizeof(float) * n);
        memset(outR, 0, sizeof(float) * n);
        codecMicDrain(n);
        codecSpkOut(outL, outR, n);
        return;
    }
    // the codec microphone (Options -> Audio): instead of the sound card input
    if(TxInputSignal == RADIO)
        codecMicIn(inL, inR, n);
    else
        codecMicDrain(n);
    // level diagnostics (log, once a second during TX): the microphone before / after the gain
    for(unsigned long i = 0; i < n; i++)
    {
        float a = fabsf(inL[i]);
        if(a > dbgMicRaw)
            dbgMicRaw = a;
    }
    switch(TxInputSignal)
    {
        case RADIO:
            pDsp->ScaleBuffer(inL, inL, n, MicScale * MicGainScale);
            pDsp->ScaleBuffer(inR, inR, n, MicScale * MicGainScale);
            for(unsigned long i = 0; i < n; i++)
            {
                float a = fabsf(inL[i]);
                if(a > dbgMicGain)
                    dbgMicGain = a;
            }
        break;
        case SINE:
            pDsp->SineWave(inL, n, PhaseAccumulator, RxFreqSignal);
            PhaseAccumulator = pDsp->CosineWave(inR, n, PhaseAccumulator, RxFreqSignal);
        break;
        case SINE_TWO_TONE:
        {
            double dump;
            // the standard two-tone test: 700 + 1900 Hz, each tone half the full scale (PEP = 1)
            pDsp->SineWave2Tone(inL, n, PhaseAccumulator, PhaseAccumulator2, TWO_TONE_F1, TWO_TONE_F2, &dump, &dump);
            pDsp->CosineWave2Tone(inR, n, PhaseAccumulator, PhaseAccumulator2, TWO_TONE_F1, TWO_TONE_F2, &PhaseAccumulator, &PhaseAccumulator2);
        }
        break;
        case NOISE:
            pDsp->Noise(inL, n);
            pDsp->Noise(inR, n);
        break;
        case TRIANGLE:
            pDsp->Triangle(inL, n, RxFreqSignal);
            memcpy(inR, inL, n*sizeof(float));
        break;
        case SAWTOOTH:
            pDsp->Sawtooth(inL, n, RxFreqSignal);
            memcpy(inR, inL, n*sizeof(float));
        break;
        case SILENCE:
            pDsp->ClearBuffer(inL, n);
            pDsp->ClearBuffer(inR, n);
        break;
        default:
        break;
    }
    if(pVoiceRec->isPlay())
        pVoiceRec->BufferIO(inL, inR, n);
    pVac->readBuf(inL, inR, n);
    if(pTci)
        pTci->txAudio(inL, inR, n);         // TCI (trx:0,true,tci): the audio of the client instead
    if(pFtPanel)
        pFtPanel->txUnit()->audio(inL, inR, n);   // FT8 / FT4 / WSPR transmitting: its waveform instead
    if(pJs8Panel)
        pJs8Panel->txUnit()->audio(inL, inR, n);  // JS8 transmitting: its waveform instead

    // FreeDV: the microphone through the modem, the modem audio into the TX DSP (DIGU)
    if(pFdv->txOn())
        pFdv->tx(inL, inR, n);

    // modulation, with the RX->TX ramp on its input and output
    int tmp = cntSwitchRxTx;
    for(unsigned long i = 0; i < n && cntSwitchRxTx < vecRamp.size(); i++, cntSwitchRxTx++)
    {
        inL[i] *= vecRamp.data()[cntSwitchRxTx];
        inR[i] *= vecRamp.data()[cntSwitchRxTx];
    }
    pDspTx->AudioCallback(inL, inR, txI, txQ, n);
    cntSwitchRxTx = tmp;
    for(unsigned long i = 0; i < n && cntSwitchRxTx < vecRamp.size(); i++, cntSwitchRxTx++)
    {
        txI[i] *= vecRamp.data()[cntSwitchRxTx];
        txQ[i] *= vecRamp.data()[cntSwitchRxTx];
    }
    pSdrCtrl->writeTxIq(txI, txQ, (int)n);     // full scale, the power is UCP 37
    {
        // TX meter and diagnostics: the peak |I + jQ|^2 of the IQ sent to the device since the
        // last reading (1.0 = full scale of the 16-bit TX0 samples)
        float pk = 0.0f;
        for(unsigned long i = 0; i < n; i++)
        {
            float e = txI[i]*txI[i] + txQ[i]*txQ[i];
            if(e > pk)
                pk = e;
        }
        if(pk > dbgTxIq)
            dbgTxIq = pk;
        if(pk > txIqPeakSq)
            txIqPeakSq = pk;
    }
    dbgTxBlocks++;
    txModMeter(txI, txQ, n);                    // AM / FM: the modulation for the TX meter
#if OWN_LEVEL_CALC
    {
        // TX level meter: the peak envelope of the IQ sent to the device
        float pk = 0.0f;
        for(unsigned long i = 0; i < n; i++)
        {
            float e = txI[i]*txI[i] + txQ[i]*txQ[i];
            if(e > pk)
                pk = e;
        }
        if(pk > txMeterPeakSq)
            txMeterPeakSq = pk;
    }
#endif

    // receivers
    if(!bSwapLineIn)
        pSdrCtrl->readRxIq(rxI, rxQ, (int)n);
    else
        pSdrCtrl->readRxIq(rxQ, rxI, (int)n);
    if(pTci)
        pTci->iq(rxI, rxQ, n);              // TCI: the receiver IQ
    if(pFt)
        pFt->iq(rxI, rxQ, n);               // FT decoders (own transmission too)
    if(ui->pbDup->isChecked())
    {
        pDsp->AudioCallback(rxI, rxQ, outL, outR, n);
        mixRx2(outL, outR, n);
    }
    else
    {
        rxTxIdle(n);                            // the receivers: frozen (see rxTxIdle)
        monitorDemod(txI, txQ, outL, outR, n);     // MON: direct, no DSP / AGC
        // the TX spectrum on the panorama: the TX IQ in the receiver convention (the same IQ the
        // monitoring receiver demodulates: right = I, left = Q), so the TX signal is where its
        // filter is drawn. (The device gets left -> I, right -> Q, MicronTrx TX_SWAP_IQ = false:
        // the TX DSP output is mirrored against the RX convention.)
        unsigned w = txSpecWr;
        for(unsigned long i = 0; i < n; i++, w++)
        {
            txSpecRe[w & (TX_SPEC_BUF - 1)] = txQ[i];
            txSpecIm[w & (TX_SPEC_BUF - 1)] = txI[i];
        }
        txSpecWr = w;
    }

    // MON: the sound at the TX volume, or silence - the sound card and the codec speaker each at
    // its own monitor volume (the monitor slider sets the one of the VOL target)
    static float cL[8192], cR[8192];
    if(ui->pbMon->isChecked() && !DspMute)
    {
        memcpy(cL, outL, sizeof(float) * n);
        memcpy(cR, outR, sizeof(float) * n);
        monitorOut(outL, outR, n, (float)MonVolume, monLimEnv);
        monitorOut(cL, cR, n, codecMonGain.load(std::memory_order_relaxed), monLimEnvC);
    }
    else
    {
        memset(outL, 0, sizeof(float) * n);
        memset(outR, 0, sizeof(float) * n);
        memset(cL, 0, sizeof(float) * n);
        memset(cR, 0, sizeof(float) * n);
    }
    codecSpkOut(cL, cR, n, 1.0f);       // the codec speaker: the monitor at its own volume / silence
    memset(inL, 0, sizeof(float) * n);
    memset(inR, 0, sizeof(float) * n);
}

// the monitor sound (TX) at the volume vol, in place: DUP - as received; else the own signal
// with the MON limiter (Options) or the soft clip (env: the limiter state of this output)
void MicronSDR::monitorOut(float *outL, float *outR, unsigned long n, float vol, float &env)
{
    // the limiter / the soft clip work at the gain of the full monitor slider; the volume comes
    // after them, so the slider changes the loudness over its whole range (before, a strong
    // signal - TONE - was held at the ceiling and the slider did nothing above ~1/5 of it)
    const float VMAX = 0.6f;                // the monitor slider at its maximum (60)
    const float post = vol / VMAX;
    if(ui->pbDup->isChecked())
    {
        pDsp->ScaleBuffer(outL, outL, n, vol);
        pDsp->ScaleBuffer(outR, outR, n, vol);
    }
    else if(monLimiter)
    {
        // MON limiter (Options -> TX/RX): the monitor slider up to +12 dB, then a peak
        // limiter at half scale - instant attack, 0.3 s release. Loud parts and acoustic
        // feedback from speakers are held down (like the AGC of the old monitor did); the
        // transmitted signal is not touched.
        const float g = VMAX * 4.0f;
        const float ceil = 0.5f;
        const float rel = expf(-1.0f / (0.3f * (float)pOpt->getSampleRate()));
        float e = env;
        for(unsigned long i = 0; i < n; i++)
        {
            float x = outL[i] * g;
            float a = fabsf(x);
            e = (a > e) ? a : a + (e - a) * rel;
            if(e > ceil)
                x *= ceil / e;
            outL[i] = outR[i] = x * post;
        }
        env = e;
    }
    else
    {
        // the own signal demodulated directly (no AGC): speech has a high crest factor, so
        // it sounds quieter than the AGC-levelled receiver - the monitor slider goes up to
        // +6 dB; only peaks above 80 % are rounded off softly (+12 dB with the knee at half
        // scale distorted strongly)
        const float g = VMAX * 2.0f;
        for(unsigned long i = 0; i < n; i++)
        {
            float x = outL[i] * g;
            float a = fabsf(x);
            if(a > 0.8f)
                x = (x > 0 ? 1.0f : -1.0f) * (0.8f + 0.2f * tanhf((a - 0.8f) / 0.2f));
            outL[i] = outR[i] = x * post;
        }
    }
}

// ---- TX spectrum (DUP off): 4096-point FFT of the last TX IQ, Blackman-Harris 4-term window
// (as the FPGA band scope), dBFS: a full-scale tone = 0 dB; bins low to high frequency, bin
// 2048 = the TX frequency - the same format as a 48 kHz band scope frame.
bool MicronSDR::txSpectrumShown()
{
    return TrxMode == TX && !ui->pbDup->isChecked() && dspTxOpened && !cwModeSent;   // CW: no TX IQ
}

static void fftRadix2(float *re, float *im, int n)
{
    for(int i = 1, j = 0; i < n; i++)
    {
        int bit = n >> 1;
        for(; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if(i < j)
        {
            std::swap(re[i], re[j]);
            std::swap(im[i], im[j]);
        }
    }
    for(int len = 2; len <= n; len <<= 1)
    {
        double ang = -2.0*M_PI/len;
        float wr = (float)cos(ang), wi = (float)sin(ang);
        for(int i = 0; i < n; i += len)
        {
            float cr = 1.0f, ci = 0.0f;
            for(int k = 0; k < len/2; k++)
            {
                int a = i + k, b = i + k + len/2;
                float tr = re[b]*cr - im[b]*ci;
                float ti = re[b]*ci + im[b]*cr;
                re[b] = re[a] - tr; im[b] = im[a] - ti;
                re[a] += tr;        im[a] += ti;
                float ncr = cr*wr - ci*wi;
                ci = cr*wi + ci*wr;
                cr = ncr;
            }
        }
    }
}

#if OWN_LEVEL_CALC
// Receiver IQ for the S-meter, in the receiver convention (as for the TX spectrum: right = I,
// left = Q), so positive frequencies are above the receiver frequency as the filter is drawn
void MicronSDR::rxSpecStore(int rx, const float *left, const float *right, unsigned long n)
{
    unsigned w = rxSpecWr[rx];
    for(unsigned long i = 0; i < n; i++, w++)
    {
        rxSpecRe[rx][w & (RX_SPEC_BUF - 1)] = right[i];
        rxSpecIm[rx][w & (RX_SPEC_BUF - 1)] = left[i];
    }
    rxSpecWr[rx] = w;
}

// Power of the receiver signal in its filter passband, dBFS (1.0 = 24-bit ADC full scale):
// FFT of the last 4096 IQ samples (Blackman-Harris 4-term), bins normalized so that a full-scale
// tone is 0 dB in its bin; the passband power is the sum of the bins in lowHz .. highHz divided by
// the equivalent noise bandwidth of the window (2.0 bins) - right for tones and for noise alike.
// The receiver IQ is centred at the receiver frequency (the device tunes RX0/RX1, DSP osc = 0).
double MicronSDR::rxPassbandDbfs(int rx, double lowHz, double highHz)
{
    const int N = 4096;
    static float win[N];
    static double winSum = 0.0, enbw = 2.0;
    static float re[N], im[N];
    if(winSum == 0.0)
    {
        double sq = 0.0;
        for(int i = 0; i < N; i++)
        {
            double x = 2.0*M_PI*i/(N - 1);
            win[i] = (float)(0.35875 - 0.48829*cos(x) + 0.14128*cos(2*x) - 0.01168*cos(3*x));
            winSum += win[i];
            sq += (double)win[i]*win[i];
        }
        enbw = N*sq/(winSum*winSum);     // 2.004 bins
    }
    if(lowHz > highHz)
        qSwap(lowHz, highHz);
    unsigned w = rxSpecWr[rx];
    for(int i = 0; i < N; i++)
    {
        unsigned k = (w - N + i) & (RX_SPEC_BUF - 1);
        re[i] = rxSpecRe[rx][k]*win[i];
        im[i] = rxSpecIm[rx][k]*win[i];
    }
    fftRadix2(re, im, N);
    const double fs = pOpt->getSampleRate() > 0 ? (double)pOpt->getSampleRate() : 48000.0;
    const double df = fs/N;
    int k0 = (int)ceil(lowHz/df), k1 = (int)floor(highHz/df);
    if(k1 < k0)
        k1 = k0 = qRound((lowHz + highHz)/2.0/df);     // narrower than a bin: the bin there
    k0 = qBound(-N/2, k0, N/2 - 1);
    k1 = qBound(-N/2, k1, N/2 - 1);
    double sum = 0.0;
    for(int k = k0; k <= k1; k++)
    {
        int b = k & (N - 1);                // negative frequencies at the top of the FFT
        sum += re[b]*(double)re[b] + im[b]*(double)im[b];
    }
    double p = sum/(winSum*winSum)/enbw;
    return 10.0*log10(p + 1e-20);
}

#endif // OWN_LEVEL_CALC

bool MicronSDR::makeTxSpectrum(float *db, float offsetDb)
{
    const int N = 4096;
    static float win[N];
    static double winSum = 0.0;
    static float re[N], im[N];
    if(winSum == 0.0)
    {
        for(int i = 0; i < N; i++)
        {
            double x = 2.0*M_PI*i/(N - 1);
            win[i] = (float)(0.35875 - 0.48829*cos(x) + 0.14128*cos(2*x) - 0.01168*cos(3*x));
            winSum += win[i];
        }
    }
    unsigned w = txSpecWr;
    for(int i = 0; i < N; i++)
    {
        unsigned k = (w - N + i) & (TX_SPEC_BUF - 1);
        re[i] = txSpecRe[k]*win[i];
        im[i] = txSpecIm[k]*win[i];
    }
    fftRadix2(re, im, N);
    double norm = 1.0/(winSum*winSum);
    for(int i = 0; i < N; i++)
    {
        int k = (i + N/2) & (N - 1);        // centre (0 Hz) to bin 2048
        double p = (re[k]*(double)re[k] + im[k]*(double)im[k])*norm;
        db[i] = (float)(10.0*log10(p + 1e-20)) + offsetDb;
    }
    return true;
}

// The panorama window on the TX spectrum (DUP off) during the transmission, the old view after
void MicronSDR::txSpectrumView(bool tx)
{
    if(tx && txSpectrumShown())
        pGraph->pGl->txViewOn((double)txFreqNow(), 48000.0);
    else
        pGraph->pGl->txViewOff();
}

// Output power and SWR display. UCP 48: bit 7 = decimal point, bits 0..6 = the number 0..127 (W);
// with the point it is a two-digit number with the point between the digits (45 -> 4.5 W).
// UCP 49: SWR x 10 (10..99 -> 1.0 .. 9.9). Bright while transmitting, dim while receiving.
void MicronSDR::placePwrSwr()
{
    if(!pwrBox)
        return;
    // (the box itself is placed by the frequency row layout, between two equal stretches)
    int h = pwrBox->height();
    int w = pwrBox->width();
    // equal gaps above, between and below by the VISIBLE glyphs: a label draws its text from the
    // top of the font box; the glyphs (capitals, digits) start (ascent - their height) lower and
    // end at the baseline (ascent) - the font's leading and descent are not counted
    QFontMetrics mp(lbPwrSwr->font()), ms(lbSwr->font());
    int capP = mp.tightBoundingRect("PWR 127.W").height();
    int capS = ms.tightBoundingRect("SWR 9.9").height();
    int offP = mp.ascent() - capP;          // glyph top inside the label
    int offS = ms.ascent() - capS;
    int g = qMax(0, (h - capP - capS) / 3);
    lbPwrSwr->setGeometry(0, g - offP, w, mp.height());
    lbSwr->setGeometry(0, g + capP + g - offS, w, ms.height());
}

void MicronSDR::updatePwrSwr()
{
    if(!lbPwrSwr || !lbSwr)
        return;
    bool tx = (TrxMode == TX) && ui->pbStart->isChecked();
    int p = ui->pbStart->isChecked() ? pSdrCtrl->outPowerByte() : 0;
    int s = ui->pbStart->isChecked() ? pSdrCtrl->swrByte() : 0;
    if(tx == pwrSwrTx && p == pwrSwrP && s == pwrSwrS)
        return;
    pwrSwrTx = tx;
    pwrSwrP = p;
    pwrSwrS = s;
    int v = p & 0x7F;
    QString pw = (p & 0x80) ? QString("%1.%2").arg(v / 10).arg(v % 10) : QString::number(v);
    if(tx && ftTxOn && pFtPanel && !ftJs8)
        pFtPanel->notePower((p & 0x80) ? v / 10.0 : (double)v);    // FTX: the power of the QSO (the log)
    QString sw = (s >= 10) ? QString::number(s / 10.0, 'f', 1) : QString("-.-");
    // colours: the frequency digits (#C5C5C5) in TX, dim in RX; SWR green / yellow / red in TX
    QString cPw = tx ? "#E6E6E6" : "#4A4A4A";
    QString cSw = "#4A4A4A";
    if(tx)
        cSw = (s >= 30) ? "#FF5050" : (s >= 20) ? "#FFD24A" : "#7CFC7C";
    lbPwrSwr->setStyleSheet("background: transparent; color: " + cPw + ";");
    lbSwr->setStyleSheet("background: transparent; color: " + cSw + ";");
    lbPwrSwr->setText("PWR " + pw + " W");
    lbSwr->setText("SWR " + sw);
}

// Leveler and ALC of the transmitter DSP (Options -> DSP): the leveler on/off, the most gain it
// may add to quiet speech (Max gain, dB), attack / hang / decay (ms); the ALC (always on, it
// only reduces): attack / decay / hang (ms)
void MicronSDR::applyLeveler()
{
    if(!pDspTx)
        return;
    pDspTx->SetTxLevelerTop((double)pOpt->ui.sbLevMaxGain->value());
    pDspTx->SetTxLevelerAttack(pOpt->ui.sbLevAttak->value());
    pDspTx->SetTxLevelerHang(pOpt->ui.sbLevHang->value());
    pDspTx->SetTxLevelerDecay(pOpt->ui.cbLevDecay->value());
    pDspTx->SetTxLevelerSt(pOpt->ui.chbLevEnable->isChecked());
    pDspTx->SetTxAlcAttack(pOpt->ui.sbAlcAttak->value());
    pDspTx->SetTxAlcDecay(pOpt->ui.sbAlcDecay->value());
    pDspTx->SetTxAlcHang(pOpt->ui.sbAlcHang->value());
    qDebug() << "TX: leveler" << pOpt->ui.chbLevEnable->isChecked() << "max gain" << pOpt->ui.sbLevMaxGain->value()
             << "dB, attack" << pOpt->ui.sbLevAttak->value() << "ms, hang" << pOpt->ui.sbLevHang->value()
             << "ms, decay" << pOpt->ui.cbLevDecay->value() << "ms; ALC" << pOpt->ui.sbAlcAttak->value()
             << pOpt->ui.sbAlcDecay->value() << pOpt->ui.sbAlcHang->value() << "ms";
}

// DUP off: MON of the own signal. The TX IQ is demodulated directly, without a DSP and without
// AGC: its level is known (at most full scale), so an AGC is not needed. The receiving DSPs get
// nothing during the transmission, so their state (AGC gain, buffers) stays as it was and the
// receiver is heard at once at its old level afterwards.
void MicronSDR::monitorFilter(bool tx)
{
    if(tx)
    {
        monMode = pModeBut->checkedId();
        monLimEnv = monLimEnvC = 0.0f;
        monPrevI = monPrevQ = 0.0f;
        monDc = 0.0f;
        modPrevI = modPrevQ = 0.0f;
        modDc = 0.0f;
        txModPeak = 0.0f;
    }
}

// Audio thread, transmitting with DUP off: the receiving DSPs (not heard). First zeros (the old
// sound leaves their buffers, so nothing stale is heard after the TX), then they are not fed at
// all: their AGC keeps the gain it had before the TX. The RX IQ rings are read (kept in step).
void MicronSDR::rxTxIdle(unsigned long n)
{
    bool zeros = rxZeroLeft > 0;
    rxIdle(n, zeros);
    if(zeros)
        rxZeroLeft -= (int)n;
}

// The second receiver's IQ ring read; with zeros = true both receiving DSPs get zeros
void MicronSDR::rxIdle(unsigned long n, bool zeros)
{
    static float z[8192], d1[8192], d2[8192];
    if(n > 8192)
        return;
    pSdrCtrl->readRx2Iq(d1, d2, (int)n);
    if(!zeros)
        return;
    memset(z, 0, sizeof(float) * n);
    pDsp->AudioCallback(z, z, d1, d2, n);
    if(rx2Running && pDsp2 && dsp2Opened)
    {
        memset(z, 0, sizeof(float) * n);
        pDsp2->AudioCallback(z, z, d1, d2, n);
    }
}

// Audio thread, just after the TX: true while the receivers still wait for the device
bool MicronSDR::rxWaitDevice(unsigned long n)
{
    if(rxWaitLeft <= 0)
        return false;
    if(!txDevPtt && rxWaitLeft > rxGuardLen)
        rxWaitLeft = rxGuardLen;        // the device is receiving: 10 ms more for the relay
    rxWaitLeft -= (int)n;
    if(rxWaitLeft > 0)
        return true;
    rxMuteLeft = rxLatencyLen;          // the pipeline time muted (rxFadeIn), then the fade-in
    rxRampPos = 0;
    return false;
}

// Receive audio after a transmission (audio thread): the stale DSP sound muted, then a fade-in
void MicronSDR::rxFadeIn(float *outL, float *outR, unsigned long n)
{
    if(rxMuteLeft <= 0 && rxRampPos >= rxRampLen)
        return;
    for(unsigned long i = 0; i < n; i++)
    {
        if(rxMuteLeft > 0)
        {
            outL[i] = outR[i] = 0.0f;
            rxMuteLeft--;
        }
        else if(rxRampPos < rxRampLen)
        {
            float g = (float)rxRampPos / (float)rxRampLen;
            outL[i] *= g;
            outR[i] *= g;
            rxRampPos++;
        }
    }
}

// AM / FM transmission: the peak modulation of the TX IQ for the TX meter (the power meter would
// show only the constant carrier). AM: |envelope - carrier| / carrier; FM: deviation / 5 kHz.
void MicronSDR::txModMeter(const float *txI, const float *txQ, unsigned long n)
{
    const int m = monMode;
    float pk = 0.0f;
    if(cntSwitchRxTx < vecRamp.size())
        return;                         // the RX->TX ramp: the carrier is still rising
    if(m == AM || m == SAM)
    {
        // the carrier = the mean envelope over about 0.3 s, started from the first sample
        // (from 0 the first readings would be huge); the depth is measured against it
        for(unsigned long i = 0; i < n; i++)
        {
            float e = sqrtf(txI[i]*txI[i] + txQ[i]*txQ[i]);
            if(modDc <= 0.0f)
                modDc = e;
            else
                modDc += 0.00007f * (e - modDc);
            // the audio part of the envelope against its room up to full scale:
            // envelope = C + (1 - C)*audio (C = the carrier), so 0 dB = the audio at full scale,
            // whatever the carrier level is (the depth itself goes over 100 % with C < 0.5)
            if(modDc > 1e-4f && modDc < 0.98f)
            {
                float d = fabsf(e - modDc) / (1.0f - modDc);
                if(d > pk)
                    pk = d;
            }
        }
    }
    else if(m == FMN)
    {
        const float k = (float)pOpt->getSampleRate() / (2.0f * (float)M_PI * 5000.0f);
        for(unsigned long i = 0; i < n; i++)
        {
            float re = txI[i]*modPrevI + txQ[i]*modPrevQ;
            float im = txQ[i]*modPrevI - txI[i]*modPrevQ;
            float d = fabsf(atan2f(im, re) * k);
            if(d > pk)
                pk = d;
            modPrevI = txI[i];
            modPrevQ = txQ[i];
        }
    }
    else
        return;
    if(pk > txModPeak)
        txModPeak = pk;
}

// The TX IQ (txI = I, txQ = Q, at most full scale) -> the monitor sound
//  SSB / DIG / DSB: the real part of the complex baseband signal is the (filtered) audio
//  AM / SAM: the envelope without its DC (the carrier)
//  FMN: the phase step per sample, 5 kHz deviation = full scale
void MicronSDR::monitorDemod(const float *txI, const float *txQ, float *outL, float *outR, unsigned long n)
{
    const int m = monMode;
    if(m == AM || m == SAM)
    {
        for(unsigned long i = 0; i < n; i++)
        {
            float e = sqrtf(txI[i]*txI[i] + txQ[i]*txQ[i]);
            if(monDc <= 0.0f)
                monDc = e;              // no click at the start (the carrier from the first sample)
            else
                monDc += 0.001f * (e - monDc);
            outL[i] = outR[i] = e - monDc;
        }
    }
    else if(m == FMN)
    {
        const float k = (float)pOpt->getSampleRate() / (2.0f * (float)M_PI * 5000.0f);
        for(unsigned long i = 0; i < n; i++)
        {
            // z[i] * conj(z[i-1])
            float re = txI[i]*monPrevI + txQ[i]*monPrevQ;
            float im = txQ[i]*monPrevI - txI[i]*monPrevQ;
            outL[i] = outR[i] = qBound(-1.0f, atan2f(im, re) * k, 1.0f);
            monPrevI = txI[i];
            monPrevQ = txQ[i];
        }
    }
    else
    {
        for(unsigned long i = 0; i < n; i++)
            outL[i] = outR[i] = txI[i];
    }
}

// The receiver the transmitter is on: RX2 with Split (TX on VFO B) and RX2 on, else RX1
int MicronSDR::txReceiver()
{
    return (ui->pbVfoB->isChecked() && rx2Running) ? 1 : 0;
}

int MicronSDR::txModeNow()
{
    int r = txReceiver();
    int m = (r == rxFocus) ? pModeBut->checkedId() : rxLive[r].mode;
    return (m < 0) ? pModeBut->checkedId() : m;
}

// Transmit frequency: VFO B with Split, else the RX1 frequency
int MicronSDR::txFreqNow()
{
    // XIT: the transmitter shifted by the XIT field (RX stays), with either VFO
    const int xit = (ui->pbXitOn->isChecked() && ui->pbXitOn->isEnabled()) ? ui->sbXit->value() : 0;
    if(ui->pbVfoB->isChecked())
        return pVfoB->value() + xit;    // VFO B holds the displayed frequency (the pitch in it)
    // CW: the device sends its carrier at the TX0 frequency itself - that is the frequency of the
    // station heard at the pitch tone (the filter centre, the pitch line, the frequency shown),
    // not the receiver's carrier (the BFO), which is the pitch below / above it (CWU / CWL)
    const int m = pModeBut->checkedId();
    const int pitch = (m == CWL || m == CWU) ? pGraph->pGl->GetPitch() : 0;
    return pGraph->pGl->GetDDSFreq() + pGraph->pGl->GetFilter() + pitch + xit;
}

void MicronSDR::SetDspTrx(bool Tx)
{
    (Tx == true) ? dspTx()->SetTxOsc(0.0) : pDsp->SetRx1Osc(-pGraph->pGl->GetFilter());
    pDsp->SetTrx((TRXMODE)Tx);
}

void MicronSDR::SetSdrTrx(bool Tx)
{
    // Micron-TRX: the transmitter is the FPGA TX0 at its own frequency (UCP 30..33); the
    // receiver, the band scope and the panorama stay where they are. The old SunSDR code moved
    // the DDS / the panorama to the TX frequency (+12 kHz in AM/FM) - TX-LINKS 6.
    if(ui->pbMute->isChecked())
        return;
    int Mode = OptBands[CurrentBandIndex].CurrentModeIndex;
    if(Tx)
    {
        pSdrCtrl->setTxFreq(txFreqNow());
        updateTxLevel();                        // Drive x power correction of the TX band
        pSdrCtrl->SetTrxMode(true);
        pSdrCtrl->setMute(!ui->pbMon->isChecked());
    }
    else
    {
        pSdrCtrl->SetTrxMode(false);
        pSdrCtrl->setMute(ui->pbMute->isChecked());
        OnChangeFilter(OptBands[CurrentBandIndex].Mode[OptBands[CurrentBandIndex].CurrentModeIndex].FilterIndex);
    }
}

void MicronSDR::OnMute(bool State)
{
    if(State)
    {
        saveVolume = ui->slVol->value();
        ui->slVol->setValue(0);
        ui->slVol->setEnabled(false);
    }
    else
    {
        ui->slVol->setEnabled(true);
        ui->slVol->setValue(saveVolume);
    }
    pSM->ui.pbMute->setChecked(State);
    ui->pbMute->setChecked(State);
    pSdrCtrl->setMute(State);
    DspMute = State;
    sendCodecVolume();                  // the codec speaker: silent while MUTE
    if(!State && ui->pbStart->isChecked() && !pMem->isWavPlay() && ((CurrentBandIndex < 12) || txAnywhere()))
    {
        ui->pbMox->setEnabled(true);
        ui->pbTone->setEnabled(true);
    }
    else
    {
        ui->pbMox->setEnabled(false);
        ui->pbTone->setEnabled(false);
    }
}

// the sound card volume (VOL, the band memory); the slider shows it when VOL sets the sound card
void MicronSDR::OnVolume(int Val)
{
    if(!volCodec)
    {
        ui->slVol->setValue(Val);
        pSM->ui.slVolume->setValue(Val);
    }
    VolumeTxToRx = Val;
    Volume = Val/100.0;
    OptBands[CurrentBandIndex].Volume = Val;
}

// the VOL slider (main window, S-meter window): the sound card or the codec speaker
void MicronSDR::onVolSlider(int v)
{
    if(!volCodec)
    {
        OnVolume(v);
        return;
    }
    ui->slVol->setValue(v);
    pSM->ui.slVolume->setValue(v);
    codecVolume = v;
    sendCodecVolume();
}

void MicronSDR::setVolTarget(bool codec)
{
    codec = codec && pOpt->chbCodecSpk->isChecked();
    if(codec != volCodec && ui->pbMute->isChecked())
    {
        // MUTE: the slider stays at 0; the value it brings back belongs to the one it sets
        if(volCodec)
            codecVolume = saveVolume;
        else
            OptBands[CurrentBandIndex].Volume = saveVolume;
        saveVolume = codec ? codecVolume : OptBands[CurrentBandIndex].Volume;
    }
    if(codec)
        Volume = OptBands[CurrentBandIndex].Volume / 100.0;    // the sound card keeps its volume
    volCodec = codec;
    {
        const QString name = codec ? "<span style=\"font-size:8pt; color:#ffb050;\">CDC:</span>"
                                   : "<span style=\"font-size:8pt;\">VOL:</span>";
        ui->label->setProperty("sliderName", name);
        ui->label->setProperty("sliderFormat", codec ? "<span style=\"font-size:8pt; color:#ffb050;\">%1</span>"
                                                     : "<span style=\"font-size:8pt;\">%1</span>");
        ui->label->setText(name);
    }
    const QString tip = codec ? "VOL: the codec speaker of Micron-TRX (click on VOL: the sound card)"
                              : "VOL: the sound card (click on VOL: the codec speaker of Micron-TRX)";
    ui->label->setToolTip(tip);
    ui->slVol->setToolTip(tip);
    if(!ui->pbMute->isChecked())
        ui->slVol->setValue(codec ? codecVolume : OptBands[CurrentBandIndex].Volume);
    // the monitor slider (TX) shows the monitor volume of the same target
    ui->slMonVol->blockSignals(true);
    ui->slMonVol->setValue(codec ? codecMonVolume : qRound(MonVolume * 100.0));
    ui->slMonVol->blockSignals(false);
    ui->slMonVol->setToolTip(codec ? "MON: the codec speaker monitor volume (click on CDC: the sound card)"
                                   : "MON: the sound card monitor volume (click on VOL: the codec speaker)");
    sendCodecVolume();
}

// the codec speaker volume: the level of the samples sent (CDA), as the sound card volume; the
// codec itself is set up once at the start (speaker gain 0 dB: full scale in = full scale out)
void MicronSDR::sendCodecVolume()
{
    codecGain = DspMute ? 0.0f : (float)(codecVolume / 100.0);
    codecMonGain = (float)(codecMonVolume / 100.0);
    codecTrim = (float)pow(10.0, pOpt->sbCodecTrim->value() / 20.0);
}

// Options -> SDR -> Audio: the codec microphone (the sound card input not used) and speaker
void MicronSDR::applyCodec()
{
    const bool mic = pOpt->chbCodecMic->isChecked();
    const bool spk = pOpt->chbCodecSpk->isChecked();
    pSdrCtrl->setCodec(mic, spk, pOpt->chbCodecBoost->isChecked());
    sendCodecVolume();
    pOpt->ui.cbPaIn->setEnabled(!mic);
    pOpt->ui.label_3->setEnabled(!mic);
    pOpt->ui.cbPaIn->setToolTip(mic ? "The microphone: the codec of Micron-TRX (Audio codec box below)" : QString());
    pOpt->chbCodecBoost->setEnabled(mic);
    if(!spk && volCodec)
        setVolTarget(false);
}

// audio thread: the receiver audio, mono, to the codec speaker before the volume (gain < 0: the
// codec volume; the monitor in TX comes with its own volume, gain 1); the trim of Options on top
void MicronSDR::codecSpkOut(const float *l, const float *r, unsigned long n, float gain)
{
    static float m[8192];
    if(n > 8192)
        return;
    const float g = 0.5f * (gain < 0.0f ? codecGain.load(std::memory_order_relaxed) : gain)
                  * codecTrim.load(std::memory_order_relaxed);
    for(unsigned long i = 0; i < n; i++)
        m[i] = g * (l[i] + r[i]);
    pSdrCtrl->writeCodecSpk(m, (int)n);
}

// audio thread, transmitting: the codec microphone into both channels (if it is on)
void MicronSDR::codecMicIn(float *l, float *r, unsigned long n)
{
    if(n > 8192 || !pSdrCtrl->codecMicOn())
        return;
    pSdrCtrl->readCodecMic(l, (int)n);
    memcpy(r, l, sizeof(float) * n);
}

// audio thread: the microphone samples taken (not used) - the ring stays at its level, so the
// microphone starts at once and with the same delay at the transmission
void MicronSDR::codecMicDrain(unsigned long n)
{
    static float d[8192];
    if(n > 8192 || !pSdrCtrl->codecMicOn())
        return;
    pSdrCtrl->readCodecMic(d, (int)n);
}

// the monitor slider (TX): the sound card or the codec speaker, as the VOL target
void MicronSDR::OnMonVolume(int Val)
{
    ui->slMonVol->setValue(Val);
    if(volCodec)
    {
        codecMonVolume = Val;
        sendCodecVolume();
    }
    else
        MonVolume = Val/100.0;
}

void MicronSDR::OnAgc(int Val)
{
    OptBands[CurrentBandIndex].RfGain = qBound((int)RF_ATT_MIN, Val, 0);   // RF of the band
    applyRfGain();
}

// Drive 0..99: the transmitter level (UCP 37), see updateTxLevel; the TX IQ is always full scale
void MicronSDR::OnDrive(int Val)
{
    ui->slDrive->setValue(Val);
    DriveScale = 1.0;
    const int slot = driveSlotOf(txFreqNow());
    if(slot == driveSlot || driveSlot < 0)
        (driveTone ? toneBand : driveBand)[slot] = Val;     // of the band transmitted on
    updateTxLevel();
}

// the Drive slot of a frequency: its amateur band, else the last slot
int MicronSDR::driveSlotOf(int freq)
{
    const int b = hamBandOf(freq);
    return (b >= 0 && b < BAND_COUNT) ? b : BAND_COUNT;
}

// UCP 37 = 255 x Drive % x power correction % of the band of the TX frequency. Drive: of that
// band, for every mode (TONE and 2 TONE too); sent at once, also while transmitting
void MicronSDR::updateTxLevel()
{
    const int f = txFreqNow();
    int b = hamBandOf(f);
    int pct = (b >= 0 && b < BAND_COUNT) ? powerPct[b] : 100;
    const int slot = driveSlotOf(f);
    if(slot != driveSlot)
    {
        // another band: the slider shows its Drive (no OnDrive: nothing to store); PureSignal: its
        // correction is of the old band (another PA / filter / loop gain)
        const bool first = driveSlot < 0;
        driveSlot = slot;
        if(pPs && !first)
            psBandChanged(slot);
        ui->slDrive->blockSignals(true);
        ui->slDrive->setValue(driveTone ? toneBand[slot] : driveBand[slot]);
        ui->slDrive->blockSignals(false);
    }
    // TONE: the Tone level of the band; every other transmission (2 TONE too): the Drive
    const int drive = ui->pbTone->isChecked() ? toneBand[slot] : driveBand[slot];
    int level = qRound(255.0 * drive / 100.0 * pct / 100.0);
    pSdrCtrl->setTxLevel(qBound(0, level, 255));
}

void MicronSDR::OnMic(int Val)
{
    ui->slMic->setValue(Val);
    MicScale = DbToValMic(Val);
    tmpMicScale = MicScale;
}

void MicronSDR::OnPitch(int Val)
{
    if(pCwdPanel)
        pCwdPanel->setCwPitch(Val);     // the CW decoder, its pitch when not AUTO
    int PitchVal = 0;
    if(pModeBut->checkedId() == CWL)
        PitchVal = -Val;
    else if(pModeBut->checkedId() == DIGL)
        PitchVal = rtdLines ? -rtdCentre : -pOpt->ui.sbDigL->value();
    else if(pModeBut->checkedId() == CWU)
        PitchVal = Val;
    else if(pModeBut->checkedId() == DIGU)
        PitchVal = rtdLines ? rtdCentre : pOpt->ui.sbDigU->value();//Val;
    else if(rtdLines && (pModeBut->checkedId() == USB || pModeBut->checkedId() == LSB))
        PitchVal = pModeBut->checkedId() == LSB ? -rtdCentre : rtdCentre;     // RTD, filter not touched
    else if(pModeBut->checkedId() == FDV)
        PitchVal = 1500;                // FreeDV: the centre of its band (the zero line, click tuning)
    if(ftOn)
        PitchVal = 0;                   // FT: the display shows the dial frequency
    pGraph->pGl->SetPitch(PitchVal);
    if((pModeBut->checkedId() != DIGL) && (pModeBut->checkedId() != DIGU))
    {
        OptBands[CurrentBandIndex].Pitch = Val;
        ui->slPitch->setValue(Val);
        ui->sbPitch->setValue(Val);
    }
    OnChangeFilter(OptBands[CurrentBandIndex].Mode[OptBands[CurrentBandIndex].CurrentModeIndex].FilterIndex);
    pSM->SetPitch(pGraph->pGl->GetPitch());
    SetFreq(pGraph->pGl->GetDDSFreq() + pGraph->pGl->GetFilter());
    if(rxFocus == 1)
        retuneRx2();            // the RX2 CW tone changed
}

void MicronSDR::timerEvent(QTimerEvent *e)
{
    float *SpBuffer;
    static float GraphBuffer[NUMS_SAMPLES_FOR_MEANE][4096];
    static int SmeterCnt = 0;
    static float Smeter = 0;
    float tmp = 0;
    SpBuffer = GraphBuffer[0];

    HEAP_CHECK("Main timer", 50);
    // CW mode of the device (UCP 46) follows the TX mode; the PC key (UCP 47) only in CW
    syncCwMode();

    // ADC overload: "ADC CLIP" on the panorama while the CLIP byte of the RX0 packets is 1
    pGraph->pGl->setAdcClip(pSdrCtrl->adcClip());     // v383: always as the device reports it
    updatePwrSwr();                     // output power / SWR display (UCP 48 / 49)

    // ATT / LNA state of the device (and ATT Auto); the compensation of the panorama dB scale
    // and of the cursor level goes with every frame (the level the frame was made with), not
    // for the TX spectrum
    attStateTick();

    // the SR step: 20 ms; the remote mode has 66.7 ms frames averaged by the server (17 ms more
    // than a line of the local mode, 50 ms): that averaging off the time constant
    pGraph->pGl->setAveragingStep(20, pSdrCtrl->isRemote() ? 17 : 0);
    // v402: with the period of the remote frames (the server's), not the measured one
    pGraph->pGl->setRemotePacing(pSdrCtrl->isRemote(), pSdrCtrl->remoteFramePeriodMs());

    // The band scope (BS0) follows the window shown on the panorama (zoom, pan, retune)
    pSdrCtrl->setPanoramaView(pGraph->pGl->viewCenterHz(), pGraph->pGl->viewSpanHz(),
                              qRound(pGraph->pGl->width() * pGraph->pGl->devicePixelRatioF()));

    // Panorama: band scope frames of the device (all panorama modes), 10..40 frames/s;
    // all frames queued since the last tick are passed on (the panorama paces them)
    static MicronTrx::Bs0Frame frame;

    if(pBandBut->checkedId() == BAND2M)
        tmp += smeter2mCorr;
    else if(pBandBut->checkedId() == BAND07M)
        tmp += smeter07mCorr;

    bool Mox = ui->pbMox->isChecked();
    // Level calibration of the panorama (dB); the bins are in the FPGA scale, the panorama
    // shows true dBFS on its dB scale (+3 * rate)
    float pre_calc = Mox ? CalibrateLevel[0] : CalibrateLevel[calIndexNow()] + tmp;

    if(txSpectrumShown())
    {
        // transmitting, DUP off: the own TX spectrum (48 kHz around the TX frequency); the
        // band scope frames are dropped meanwhile
        while(pSdrCtrl->readBs0Frame(&frame))
            ;
        if(makeTxSpectrum(SpBuffer, 0.0f))     // dBFS of the TX IQ: no receiver calibration
        {
            QElapsedTimer t;
            t.start();
            pGraph->pGl->SetDeviceFrame(SpBuffer, (double)txFreqNow(), 48000.0, 0, t.msecsSinceReference());
        }
    }
    while(!txSpectrumShown() && pSdrCtrl->readBs0Frame(&frame))
    {
        for(int i = 0; i < MicronTrx::BS0_BINS; i++)
            SpBuffer[i] = frame.db[i] + pre_calc;
        double cal = pSdrCtrl->frequencyCalibration();
        double spanHz = MicronTrx::bs0SpanHz(frame.rate);
        // 2048-bin frame (every bin doubled): its centre is half a 4096-bin lower; a mirrored
        // frame (negative centre, bins reversed) is one bin (+ that half bin) higher
        double centerHz = frame.mirrored
                        ? frame.centerHz + spanHz / 4096.0 + (frame.half ? spanHz / 8192.0 : 0.0)
                        : frame.centerHz - (frame.half ? spanHz / 8192.0 : 0.0);
        // ATT / LNA compensation of this frame: the level the device reported while it was made
        // and its RF gain (an ATT / LNA step moves the held levels of the panorama with it)
        const bool tagged = echoTrusted && frame.att >= 0;
        const int fa = tagged ? frame.att : cmdAtt;
        const bool fl = tagged ? frame.lna : cmdLna;
        pGraph->pGl->SetDeviceFrame(SpBuffer, centerHz / cal, spanHz / cal, frame.rate, frame.timeMs,
                                    compDbFor(fa, fl), (float)gainOf(fa, fl, lnaLevel));
    }
    HEAP_CHECK("Main frames passed", 50);
    // SDR-Micron: the panorama is the 192 kHz around the receiver - the receiver kept in the middle
    // of the screen (a new frequency moves the spectrum, not the filter; as the FT mode does)
    if(!devHasTx() && !ftOn && TrxMode != TX && isStarted && QApplication::mouseButtons() == Qt::NoButton
       && pGraph->pGl->GetFilter() != 0)
    {
        const int rx = pGraph->pGl->GetDDSFreq() + pGraph->pGl->GetFilter();
        pGraph->pGl->SetDDSFreq(rx);
        pGraph->pGl->SetFilter(0);
        OnChangeMainFreq(rx);
    }
    // ATT Auto: the noise floor of the frame the panorama has just shown
    {
        double fdb;
        float fg;
        if(pGraph->pGl->takeNoiseFloor(&fdb, &fg))
        {
            ftSettleCheck();
            autoAttMeasure(fdb, fg);
            autoRfMeasure(fdb, fg);
        }
    }
    // the TX frequency kept in the device while receiving too: in CW the device keys from its own
    // paddle input (no PC start of the TX), it must transmit on the frequency tuned now - not on
    // that of the last PC transmission (setTxFreq sends a UCP only on a change)
    if(TrxMode != TX && isStarted && pSdrCtrl)
        pSdrCtrl->setTxFreq(txFreqNow());
    // S-meter: power in the filter passband of the active receiver, from its IQ (dBFS), plus the
    // S-meter calibration of Options -> Calibration (0 dB: full scale = 0 dBm)
    const int smRx = (rxFocus == 1 && rx2Running && dsp2Opened) ? 1 : 0;
    DspUnit *smDsp = smRx ? pDsp2 : pDsp;
    // the remote mode: the S-meter calibration of the server (of its transceiver)
    const double smCal = pSdrCtrl->isRemote() ? (double)pSdrCtrl->pTrx->remoteSmeterCal() : smeterCal;
#if OWN_LEVEL_CALC
    float rxDbm = (float)(rxPassbandDbfs(smRx, smDsp->rxLow, smDsp->rxHigh) + smCal);
#else
    // QUISK: mean power of the receiver signal after its filter (the passband only), per block of
    // 1024 samples, x 1024 (the DttSP scale: IQ 1.0 = +30.1 dB), plus the calibration; the
    // average: exponential over the dB of the blocks (0.95 / 0.05 per block, about 0.4 s) - the
    // noise averaging of Options -> Calibration -> S-Meter
    float rxDbm = smDsp->CalculateMeters(smeterAvg ? AVG_SIGNAL_STRENGTH : SIGNAL_STRENGTH) + (float)smCal;
#endif
    rxDbm += attCompDb();                   // ATT / LNA compensation (0 when off)
    if(pTci)
        pTci->setRxDbm(rxDbm);              // TCI: rx_smeter, rx_sensors
    if(pFdvPanel)
        pFdvPanel->setTx(TrxMode == TX);    // the free text: read-only exactly while transmitting
    if(pPs && ++psTick >= 4)
    {
        psTick = 0;
        updatePsButton();
    }
    if(TrxMode != TX && pFdv->isRxOn())
    {
        // FreeDV: SNR, sync and the last callsign on the meter
        FdvUnit::Status fst;
        if(pFdv->status(&fst))
        {
            // the 8 characters received (RADE callsign / the reliable text): on the S-meter
            pSmeter->SetFdvStatus(fst.sync != 0, fst.snrDb, QString::fromLatin1(fst.callsign));
            fdvCallSerial = fst.callsignSerial;
            if(fst.sync && !fdvLastSync && pFdvPanel)
                pFdvPanel->clearRx();                   // a new reception: the free text from the start
            fdvLastSync = fst.sync != 0;
        }
        const QString rt = pFdv->readText();            // 1600 / 700D / 700E: the free text
        if(!rt.isEmpty() && pFdvPanel)
            pFdvPanel->addReceived(rt);
    }
    if(TrxMode != TX && smCompAtMs == 0)    // held while the ATT / LNA change passes the DSP
        pSM->SetDbm(rxDbm);
    if(TrxMode == TX)
    {
        // TX meter: the peak envelope of the TX IQ (the signal the device transmits and the TX
        // spectrum shows), dBFS: 0 dB = full scale, about 4 readings per second
        if(++dbgTxTick >= 50)       // about once a second: the TX levels into the log
        {
            dbgTxTick = 0;
            auto db = [](double v) { return 20.0*log10(qMax(v, 1e-9)); };
            // a peak of exactly 0 (all samples zero) is written as "0", not as a dB value
            auto dbs = [&db](double v) { return v > 0.0 ? QString::number(db(v), 'f', 1) + " dBFS" : QString("0 (all zero)"); };
            qDebug().noquote().nospace() << "TX levels: mic raw " << dbs(dbgMicRaw)
                     << (pSdrCtrl->codecMicOn() ? " (codec)" : " (sound card)")
                     << ", after gain " << dbs(dbgMicGain)
                     << " (Mic " << ui->slMic->value() << " dB, Mic In " << pOpt->ui.sbMicInGain->value()
                     << " dB), TX IQ peak " << QString::number(db(sqrt(dbgTxIq)), 'f', 1)
                     << " dBFS, WDSP out " << QString::number(10.0*log10(qMax((double)pDspTx->CalculateMeters(PWR), 1e-12)), 'f', 1)
                     << " dB, leveler gain " << QString::number(pDspTx->CalculateMeters(LVL_G), 'f', 1)
                     << " dB, ALC gain " << QString::number(pDspTx->CalculateMeters(ALC_G), 'f', 1)
                     << " dB, input " << (int)TxInputSignal << ", blocks " << dbgTxBlocks
                     << ", mic ring fill " << pSdrCtrl->pAudio->micFill.load()
                     << " drops " << pSdrCtrl->pAudio->micDrops.load()
                     << " underruns " << pSdrCtrl->pAudio->micUnderruns.load();
            dbgMicRaw = dbgMicGain = 0.0f;
            dbgTxIq = 0.0f;
            dbgTxBlocks = 0;
        }
        // ALC of the transmitter DSP: its gain now (0 dB = not reducing), every tick; the meter
        // shows a reduction at once and lets it go slowly. CW: no TX DSP (the device keys).
        pSmeter->SetAlcMeterVal((dspTxOpened && !cwModeSent) ? pDspTx->CalculateMeters(ALC_G) : 0.0);
        // the microphone peak at the TX DSP input (dBFS) for the Mic / ALC meter
        pSmeter->SetMicLevelVal((dspTxOpened && !cwModeSent) ? pDspTx->CalculateMeters(MIC) : -60.0);
        {
            // Power / SWR meter: measured by the device (UCP 48: W, bit 7 = tenths; UCP 49: SWR x 10)
            const int p = pSdrCtrl->outPowerByte();
            const int s = pSdrCtrl->swrByte();
            const double w = (p & 0x80) ? (p & 0x7F) / 10.0 : (double)(p & 0x7F);
            pSmeter->SetPowerMeterVal(w);
            pSmeter->SetSwrMeterVal(s >= 10 ? s / 10.0 : 1.0);
        }
        SmeterCnt++;
        if(SmeterCnt > 12)
        {
            // the peak of the TX IQ the device gets since the last reading, dBFS (0 dB = full
            // scale of the 16-bit samples). The DSP PWR meter is not a held peak: read 4 times a
            // second it showed -20 .. -60 dB for speech whose IQ peaks were at full scale.
            float pk = txIqPeakSq;
            txIqPeakSq = 0.0f;
            if(monMode == AM || monMode == SAM || monMode == FMN)
            {
                // AM / FM: the TX power is the constant carrier - the meter shows the modulation
                // instead (AM: the audio at full scale = 0 dB; FM: 5 kHz deviation = 0 dB)
                pk = txModPeak*txModPeak;
                txModPeak = 0.0f;
            }
            pSmeter->SetMicMeterVal(10.0*log10(qMax(pk, 1e-12f)));
            SmeterCnt = 0;
            Smeter = 0;
        }
    }
    else
    {
        Smeter += pow(10.0, rxDbm/10.0);    // power average over the meter period
        SmeterCnt++;
        if(SmeterCnt > 6)
        {
            Smeter = 10.0*log10(Smeter/SmeterCnt + 1e-30) + tmp;
            pSmeter->SetSMeterVal(Smeter);
            SmeterCnt = 0;
            Smeter = 0;
        }
    }
}

void MicronSDR::OnChangeFilterFreq(int Freq)
{
    FilterPosFreq = Freq;
    pDsp->SetRx1Osc(-Freq);
    dspTx()->SetTxOsc(0.0);        // Micron: TX0 is tuned to the TX frequency, no DSP offset (TX-LINKS 7)
    SetFreq(Freq + pGraph->pGl->GetDDSFreq());
    MainFreqChange(Freq + pGraph->pGl->GetDDSFreq());
}

// Negative frequency (below 0 the receiver shows the mirror image): the digits show |f| and
// a "-" in front of the first digit
static bool g_freqNegative = false;

void MicronSDR::SetScaleNum(long int Num)
{
    Num += pGraph->pGl->GetPitch();
    pSM->SetFreq((int)Num);
    g_freqNegative = Num < 0;
    if(g_freqNegative)
        Num = -Num;
    if(Num > 2000000000)
        Num = 2000000000;
    int Digits[10];
    bool IsEnable = false;
    int Temp = Num;
    QString StrTemp;
    StrTemp.setNum(Num);
    Digits[9] = Num/1000000000;
    Temp -= Digits[9]*1000000000;
    Digits[8] = Temp/100000000;
    Temp -= Digits[8]*100000000;
    Digits[7] = Temp/10000000;
    Temp -= Digits[7]*10000000;
    Digits[6] = Temp/1000000;
    Temp -= Digits[6]*1000000;
    Digits[5] = Temp/100000;
    Temp -= Digits[5]*100000;
    Digits[4] = Temp/10000;
    Temp -= Digits[4]*10000;
    Digits[3] = Temp/1000;
    Temp -= Digits[3]*1000;
    Digits[2] = Temp/100;
    Temp -= Digits[2]*100;
    Digits[1] = Temp/10;
    Temp -= Digits[1]*10;
    Digits[0] = Temp;
    pDg0->Set(Digits[0]);
    pDg1->Set(Digits[1]);
    pDg2->Set(Digits[2]);
    pDg3->Set(Digits[3]);
    pDg4->Set(Digits[4]);
    pDg5->Set(Digits[5]);
    pDg6->Set(Digits[6]);
    pDg7->Set(Digits[7]);
    pDg8->Set(Digits[8]);
    pDg9->Set(Digits[9]);

    if(Digits[9] == 0)
    {
        IsEnable = false;
        pDg9->SetEnableNum(false);
    }
    else
    {
        IsEnable = true;
        pDg9->SetEnableNum(true);
    }

    if(Digits[8] == 0 && !IsEnable)
    {
        IsEnable = false;
        pDg8->SetEnableNum(false);
    }
    else
    {
        IsEnable = true;
        pDg8->SetEnableNum(true);
    }

    if(Digits[7] == 0 && !IsEnable)
    {
        IsEnable = false;
        pDg7->SetEnableNum(false);
    }
    else
    {
        IsEnable = true;
        pDg7->SetEnableNum(true);
    }

    if(Digits[6] == 0 && !IsEnable)
    {
        IsEnable = false;
        pDg6->SetEnableNum(false);
    }
    else
    {
        IsEnable = true;
        pDg6->SetEnableNum(true);
    }

    if(g_freqNegative)
    {
        Didgit *dg[10] = { pDg0, pDg1, pDg2, pDg3, pDg4, pDg5, pDg6, pDg7, pDg8, pDg9 };
        int hi = 0;
        for(int k = 9; k > 0; k--)
            if(Digits[k] != 0)
            {
                hi = k;
                break;
            }
        if(hi < 9)
            dg[hi + 1]->SetMinus();
    }
}

int MicronSDR::LoadNum()
{
    int x = 0;
    x += pDg0->Get();
    x += pDg1->Get()*10;
    x += pDg2->Get()*100;
    x += pDg3->Get()*1000;
    x += pDg4->Get()*10000;
    x += pDg5->Get()*100000;
    x += pDg6->Get()*1000000;
    x += pDg7->Get()*10000000;
    x += pDg8->Get()*100000000;
    x += pDg9->Get()*1000000000;
    if(g_freqNegative)
        x = -x;
    x -= pGraph->pGl->GetPitch();
    return x;
}

void MicronSDR::LoadChangeNum()
{
    FreqNum = LoadNum();
    pGraph->pGl->SetDDSFreq(FreqNum - pGraph->pGl->GetFilter());
    pGraph->pGl->SetFilter2(-pGraph->pGl->GetDDSFreq() + pVfoB->value());
    MainFreqChange(FreqNum);
}

void MicronSDR::LowDig0()
{
    if(FreqNum - 1 >= FreqMin)
        FreqNum -= 1;
    SetScaleNum(FreqNum);
    LoadChangeNum();
}

void MicronSDR::LowDig1()
{
    if(FreqNum - 10 >= FreqMin)
        FreqNum -= 10;
    SetScaleNum(FreqNum);
    LoadChangeNum();
}

void MicronSDR::LowDig2()
{
    if(FreqNum - 100 >= FreqMin)
        FreqNum -= 100;
    SetScaleNum(FreqNum);
    LoadChangeNum();
}

void MicronSDR::LowDig3()
{
    if(FreqNum - 1000 >= FreqMin)
        FreqNum -= 1000;
    SetScaleNum(FreqNum);
    LoadChangeNum();
}

void MicronSDR::LowDig4()
{
    if(FreqNum - 10000 >= FreqMin)
        FreqNum -= 10000;
    SetScaleNum(FreqNum);
    LoadChangeNum();
}

void MicronSDR::LowDig5()
{
    if(FreqNum - 100000 >= FreqMin)
        FreqNum -= 100000;
    SetScaleNum(FreqNum);
    LoadChangeNum();
}

void MicronSDR::LowDig6()
{
    if(FreqNum - 1000000 >= FreqMin)
        FreqNum -= 1000000;
    SetScaleNum(FreqNum);
    LoadChangeNum();
}

void MicronSDR::LowDig7()
{
    if(FreqNum - 10000000 >= FreqMin)
        FreqNum -= 10000000;
    SetScaleNum(FreqNum);
    LoadChangeNum();
}

void MicronSDR::LowDig8()
{
    if(FreqNum - 100000000 >= FreqMin)
        FreqNum -= 100000000;
    SetScaleNum(FreqNum);
    LoadChangeNum();
}

void MicronSDR::LowDig9()
{
    if(FreqNum - 1000000000 >= FreqMin)
        FreqNum -= 1000000000;
    SetScaleNum(FreqNum);
    LoadChangeNum();
}

void MicronSDR::HighDig0()
{
    if(FreqNum + 1 <= FreqMax)
        FreqNum += 1;
    SetScaleNum(FreqNum);
    LoadChangeNum();
}

void MicronSDR::HighDig1()
{
    if(FreqNum + 10 <= FreqMax)
        FreqNum += 10;
    SetScaleNum(FreqNum);
    LoadChangeNum();
}

void MicronSDR::HighDig2()
{
    if(FreqNum + 100 <= FreqMax)
        FreqNum += 100;
    SetScaleNum(FreqNum);
    LoadChangeNum();
}

void MicronSDR::HighDig3()
{
    if(FreqNum + 1000 <= FreqMax)
        FreqNum += 1000;
    SetScaleNum(FreqNum);
    LoadChangeNum();
}

void MicronSDR::HighDig4()
{
    if(FreqNum + 10000 <= FreqMax)
        FreqNum += 10000;
    SetScaleNum(FreqNum);
    LoadChangeNum();
}

void MicronSDR::HighDig5()
{
    if(FreqNum + 100000 <= FreqMax)
        FreqNum += 100000;
    SetScaleNum(FreqNum);
    LoadChangeNum();
}

void MicronSDR::HighDig6()
{
    if(FreqNum + 1000000 <= FreqMax)
        FreqNum += 1000000;
    SetScaleNum(FreqNum);
    LoadChangeNum();
}

void MicronSDR::HighDig7()
{
    if(FreqNum + 10000000 <= FreqMax)
        FreqNum += 10000000;
    SetScaleNum(FreqNum);
    LoadChangeNum();
}

void MicronSDR::HighDig8()
{
    if(FreqNum + 100000000 <= FreqMax)
        FreqNum += 100000000;
    SetScaleNum(FreqNum);
    LoadChangeNum();
}

void MicronSDR::HighDig9()
{
    if(FreqNum + 1000000000.0 <= (double)FreqMax)
        FreqNum += 1000000000;
    SetScaleNum(FreqNum);
    LoadChangeNum();
}

// TX IQ image rejection: removed (Micron-TRX: digital TX, no IQ imbalance to correct)
void MicronSDR::OnChangeTxGainRej(double)
{
}

void MicronSDR::OnChangeTxPhaseRej(double)
{
}

void MicronSDR::OnChangeTxGainRejCw(double)
{
}

void MicronSDR::OnChangeTxPhaseRejCw(double)
{
}

void MicronSDR::SetFreqMin(int Value)
{
    FreqMin = Value;
}

void MicronSDR::SetFreqMax(int Value)
{
    FreqMax = Value;
}

void MicronSDR::SetFreq(int Freq)
{
    FreqNum = Freq;
    SetScaleNum(Freq);
}

void MicronSDR::MnAddNewFreq(int Freq, int FilterFreq)
{
    QString Str;
    int Counts;
    double TempFreq = Freq;
    TempFreq /= 1000000.0;
    Str.setNum(TempFreq, 'f', 6);
    Counts = pMenuFreqUpDown->actions().count();
    if(pMenuFreqUpDown->actions().indexOf(pFupDownAct->checkedAction()) < (pMenuFreqUpDown->actions().count()-1))
    {
        int Temp = pMenuFreqUpDown->actions().count()-1 - pMenuFreqUpDown->actions().indexOf(pFupDownAct->checkedAction());
        for(int i = 0 ; i < Temp; i++)
             pMenuFreqUpDown->removeAction(pMenuFreqUpDown->actions().last());
    } else if(Counts >= MAX_FREQ_MEMORIES)
        pMenuFreqUpDown->removeAction(pMenuFreqUpDown->actions().at(0));
    pMenuFreqUpDown->addAction(Str + " MHz");
    pMenuFreqUpDown->actions().last()->setData(FilterFreq);
    pFupDownAct->addAction(pMenuFreqUpDown->actions().last());
    pMenuFreqUpDown->actions().last()->setCheckable(true);
    pMenuFreqUpDown->actions().last()->setChecked(true);
}

void MicronSDR::OnMnNext()
{
    int Index;
    Index = pMenuFreqUpDown->actions().indexOf(pFupDownAct->checkedAction());
    if(Index < pMenuFreqUpDown->actions().count()-1)
        pMenuFreqUpDown->actions().at(++Index)->setChecked(true);
    OnMenuFreqUpDownChanged(pFupDownAct->checkedAction());
}

void MicronSDR::OnMnPrev()
{
    int Index;
    Index = pMenuFreqUpDown->actions().indexOf(pFupDownAct->checkedAction());
    if(Index > 0)
        pMenuFreqUpDown->actions().at(--Index)->setChecked(true);
    OnMenuFreqUpDownChanged(pFupDownAct->checkedAction());
}

void MicronSDR::OnMenuFreqUpDownChanged(QAction* pAct)
{
    if(txFreqLocked())
        return;                         // no frequency change during the transmission
    QString Str;
    int DdsFreqVal, FilterFreqVal;
    Str = pAct->iconText();
    Str.replace(QString(" MHz"), QString(" "));
    double Freq = Str.toDouble();
    Freq *= 1000000.0f;
    DdsFreqVal = (int)Freq - pGraph->pGl->GetFilter();
    FilterFreqVal = pAct->data().toInt();
    pGraph->pGl->SetFilter(pAct->data().toInt());
    FilterFreqVal = pGraph->pGl->GetFilter();
    pGraph->pGl->SetDDSFreq((int)Freq - pGraph->pGl->GetFilter());
    SetFreq(Freq);
    MnMainFreq = FreqNum;
    MainFreqChange((int)Freq);
    FilterFreqVal++;
    FilterFreqVal++;
}

void MicronSDR::OnMnFudTimeout()
{
    if((FreqNum != MnMainFreq) && (FreqNum >= 1000000))
    {
        MnAddNewFreq(FreqNum, pGraph->pGl->GetFilter());
        MnMainFreq = FreqNum;
    }
    pMnFudTimer->stop();
}

void MicronSDR::OnChangeMainFreq(int Freq)
{
    MainFreqChange(pGraph->pGl->GetDDSFreq() + pGraph->pGl->GetFilter());
    SetFreq(pGraph->pGl->GetDDSFreq() + pGraph->pGl->GetFilter());

}

void MicronSDR::OnChangeStationFreq(int Freq)
{
    if(txFreqLocked() || (ftOn && !ftTuning))
    {
        SetScaleNum(FreqNum);           // no frequency change during the transmission: the display back
        return;
    }
    pGraph->pGl->SetDDSFreq(Freq - pGraph->pGl->GetFilter());
    SetFreq(Freq);
    MainFreqChange(Freq);
}

void MicronSDR::OnChangeMainFreqWithWdgMem(int Freq, int Mode)
{
    if(txFreqLocked() || ftOn)
        return;                         // no frequency change during the transmission
    if(Mode == DRM || !pModeBut->button(Mode))     // DRM, DSB removed (no button): AM instead
        Mode = AM;
    SetFreq(Freq);
    MainFreqChange(Freq);
    if(pModeBut->checkedId() != Mode)
    {
        pModeBut->button(Mode)->setChecked(true);
        OnChangeMode(Mode);
    }
    pGraph->pGl->SetDDSFreq(Freq - pGraph->pGl->GetFilter());
}

void MicronSDR::OnChangeLowFilterFreq(int FLow)
{
    double Low, High;
    pGraph->pGl->GetBandFilter(Low, High);
    Low = FLow;
    if(ui->pbMox->isChecked())
    {
        switch(pModeBut->checkedId())
        {
        case LSB:
        case CWL:
            if(Low < -pOpt->ui.sbTxOutFilterFreqSsb->maximum())
            {
                Low = -pOpt->ui.sbTxOutFilterFreqSsb->maximum();
                pGraph->pGl->SetBandFilter(Low, High);
            }
            pOpt->ui.sbTxInFilterFreqSsb->setValue(qAbs(High));
            pOpt->ui.sbTxOutFilterFreqSsb->setValue(qAbs(Low));
            break;
        case DIGL:
            if(Low < -pOpt->ui.sbTxOutFilterFreqDig->maximum())
            {
                Low = -pOpt->ui.sbTxOutFilterFreqDig->maximum();
                pGraph->pGl->SetBandFilter(Low, High);
            }
            pOpt->ui.sbTxInFilterFreqDig->setValue(qAbs(High));
            pOpt->ui.sbTxOutFilterFreqDig->setValue(qAbs(Low));
            break;
        case USB:
        case CWU:
            if(Low < pOpt->ui.sbTxInFilterFreqSsb->minimum())
            {
                Low = pOpt->ui.sbTxOutFilterFreqSsb->minimum();
                pGraph->pGl->SetBandFilter(Low, High);
            }
            pOpt->ui.sbTxInFilterFreqSsb->setValue(Low);
            pOpt->ui.sbTxOutFilterFreqSsb->setValue(High);
            break;
        case DIGU:
            if(Low < pOpt->ui.sbTxInFilterFreqDig->minimum())
            {
                Low = pOpt->ui.sbTxOutFilterFreqDig->minimum();
                pGraph->pGl->SetBandFilter(Low, High);
            }
            pOpt->ui.sbTxInFilterFreqDig->setValue(Low);
            pOpt->ui.sbTxOutFilterFreqDig->setValue(High);
            break;
        case DSB:
        case AM:
        case SAM:
            if(Low < -pOpt->ui.sbTxOutFilterFreqAm->maximum())
            {
                Low = -pOpt->ui.sbTxOutFilterFreqAm->maximum();
                pGraph->pGl->SetBandFilter(Low, High);
            }
            High = -Low;
            pGraph->pGl->SetHighBand((int)High);
            pOpt->ui.sbTxOutFilterFreqAm->setValue(High);
            break;
        case FMN:
            if(Low < -pOpt->ui.sbTxOutFilterFreqFmn->maximum())
            {
                Low = -pOpt->ui.sbTxOutFilterFreqFmn->maximum();
                pGraph->pGl->SetBandFilter(Low, High);
            }
            High = -Low;
            pGraph->pGl->SetHighBand((int)High);
            pOpt->ui.sbTxOutFilterFreqFmn->setValue(High);
            break;
        case FDV:
            break;
        case DRM:
            break;
        default:
            break;
        }
        SetTxFilter();
        return;
    }
    int CurrMode, CurrFilterIdx;
    CurrMode = OptBands[CurrentBandIndex].CurrentModeIndex;
    CurrFilterIdx = OptBands[CurrentBandIndex].Mode[OptBands[CurrentBandIndex].CurrentModeIndex].FilterIndex;
    pFiltBut->button(8)->setChecked(true);
    OptBands[CurrentBandIndex].Mode[OptBands[CurrentBandIndex].CurrentModeIndex].FilterIndex = 8;
    dspRx()->SetFilter(Low, High, 2048, RX);
    OptBands[CurrentBandIndex].Mode[CurrMode].VarFilterL = Low;
    OptBands[CurrentBandIndex].Mode[CurrMode].VarFilterH = High;
    if(ui->pbMox->isChecked())
        SetTxFilter();

    disconnect(ui->sbVarLowFreq, SIGNAL(valueChanged(int)), this, SLOT(OnChangeBandFilter(int)));
    ui->sbVarLowFreq->setValue(FLow);
    connect(ui->sbVarLowFreq, SIGNAL(valueChanged(int)), this, SLOT(OnChangeBandFilter(int)));
}

void MicronSDR::OnChangeHighFilterFreq(int Fhigh)
{
    double Low, High;
    pGraph->pGl->GetBandFilter(Low, High);
    High = Fhigh;
    if(ui->pbMox->isChecked())
    {
        switch(pModeBut->checkedId())
        {
        case LSB:
        case CWL:
            pOpt->ui.sbTxInFilterFreqSsb->setMaximum(qAbs(Low) - 100);
            if(High > -pOpt->ui.sbTxInFilterFreqSsb->minimum())
            {
                High = -pOpt->ui.sbTxInFilterFreqSsb->minimum();
                pGraph->pGl->SetBandFilter(Low, High);
            }
            pOpt->ui.sbTxInFilterFreqSsb->setValue(qAbs(High));
            pOpt->ui.sbTxOutFilterFreqSsb->setValue(qAbs(Low));
            break;
        case DIGL:
            pOpt->ui.sbTxInFilterFreqDig->setMaximum(qAbs(Low) - 100);
            if(High > -pOpt->ui.sbTxInFilterFreqDig->minimum())
            {
                High = -pOpt->ui.sbTxInFilterFreqDig->minimum();
                pGraph->pGl->SetBandFilter(Low, High);
            }
            pOpt->ui.sbTxInFilterFreqDig->setValue(qAbs(High));
            pOpt->ui.sbTxOutFilterFreqDig->setValue(qAbs(Low));
            break;
        case USB:
        case CWU:
            pOpt->ui.sbTxInFilterFreqSsb->setMaximum(Fhigh - 100);
            if(High > pOpt->ui.sbTxOutFilterFreqSsb->maximum())
            {
                High = pOpt->ui.sbTxOutFilterFreqSsb->maximum();
                pGraph->pGl->SetBandFilter(Low, High);
            }
            pOpt->ui.sbTxInFilterFreqSsb->setValue(Low);
            pOpt->ui.sbTxOutFilterFreqSsb->setValue(High);
            break;
        case DIGU:
            pOpt->ui.sbTxInFilterFreqDig->setMaximum(Fhigh - 100);
            if(High > pOpt->ui.sbTxOutFilterFreqDig->maximum())
            {
                High = pOpt->ui.sbTxOutFilterFreqDig->maximum();
                pGraph->pGl->SetBandFilter(Low, High);
            }
            pOpt->ui.sbTxInFilterFreqDig->setValue(Low);
            pOpt->ui.sbTxOutFilterFreqDig->setValue(High);
            break;
        case DSB:
        case AM:
        case SAM:
            if(High > pOpt->ui.sbTxOutFilterFreqAm->maximum())
            {
                High = pOpt->ui.sbTxOutFilterFreqAm->maximum();
                pGraph->pGl->SetBandFilter(Low, High);
            }
            Low = -High;
            pGraph->pGl->SetLowBand((int)Low);
            pOpt->ui.sbTxOutFilterFreqAm->setValue(High);
            break;
        case FMN:
            if(High > pOpt->ui.sbTxOutFilterFreqFmn->maximum())
            {
                High = pOpt->ui.sbTxOutFilterFreqFmn->maximum();
                pGraph->pGl->SetBandFilter(Low, High);
            }
            Low = -High;
            pGraph->pGl->SetLowBand((int)Low);
            pOpt->ui.sbTxOutFilterFreqFmn->setValue(High);
            break;
        case FDV:
            break;
        case DRM:
            break;
        default:
            break;
        }
        SetTxFilter();
        return;
    }
    int CurrMode, CurrFilterIdx;
    CurrMode = OptBands[CurrentBandIndex].CurrentModeIndex;
    CurrFilterIdx = OptBands[CurrentBandIndex].Mode[OptBands[CurrentBandIndex].CurrentModeIndex].FilterIndex;
    pFiltBut->button(8)->setChecked(true);
    OptBands[CurrentBandIndex].Mode[OptBands[CurrentBandIndex].CurrentModeIndex].FilterIndex = 8;
    dspRx()->SetFilter(Low, High, 2048, RX);
    OptBands[CurrentBandIndex].Mode[CurrMode].VarFilterL = Low;
    OptBands[CurrentBandIndex].Mode[CurrMode].VarFilterH = High;
    if(ui->pbMox->isChecked())
        SetTxFilter();

    disconnect(ui->sbVarHighFreq, SIGNAL(valueChanged(int)), this, SLOT(OnChangeBandFilter(int)));
    ui->sbVarHighFreq->setValue(Fhigh);
    connect(ui->sbVarHighFreq, SIGNAL(valueChanged(int)), this, SLOT(OnChangeBandFilter(int)));
}

void MicronSDR::OnSbTxFilterChanged(int Param)
{
    double Low, High;
    if(ui->pbMox->isChecked())
    {
        switch(pModeBut->checkedId())
        {
        case LSB:
        case CWL:
            Low = -pOpt->ui.sbTxOutFilterFreqSsb->value();
            High = -pOpt->ui.sbTxInFilterFreqSsb->value();
            pOpt->ui.sbTxInFilterFreqSsb->setMaximum(qAbs(Low) - 100);
            pGraph->pGl->SetBandFilter(Low, High);
        break;
        case DIGL:
            Low = -pOpt->ui.sbTxOutFilterFreqDig->value();
            High = -pOpt->ui.sbTxInFilterFreqDig->value();
            pOpt->ui.sbTxInFilterFreqDig->setMaximum(qAbs(Low) - 100);
            pGraph->pGl->SetBandFilter(Low, High);
        break;
        case USB:
        case CWU:
            High = pOpt->ui.sbTxOutFilterFreqSsb->value();
            Low = pOpt->ui.sbTxInFilterFreqSsb->value();
            pOpt->ui.sbTxInFilterFreqSsb->setMaximum(High - 100);
            pGraph->pGl->SetBandFilter(Low, High);
        break;
        case DIGU:
            High = pOpt->ui.sbTxOutFilterFreqDig->value();
            Low = pOpt->ui.sbTxInFilterFreqDig->value();
            pOpt->ui.sbTxInFilterFreqDig->setMaximum(High - 100);
            pGraph->pGl->SetBandFilter(Low, High);
        break;
        case DSB:
        case AM:
        case SAM:
            High = pOpt->ui.sbTxOutFilterFreqAm->value();
            Low = -High;
            pGraph->pGl->SetBandFilter(-High, High);
        break;
        case FMN:
            High = pOpt->ui.sbTxOutFilterFreqFmn->value();
            Low = -High;
            pGraph->pGl->SetBandFilter(-High, High);
        break;
        default:
        break;
        }
        SetTxFilter();
        return;
    }
    else
    {
        QPoint band;
        switch(pModeBut->checkedId())
        {
        case LSB:
        case CWL:
            band.setX(-pOpt->ui.sbTxOutFilterFreqSsb->value());
            band.setY(-pOpt->ui.sbTxInFilterFreqSsb->value());
            break;
        case DIGL:
            band.setX(-pOpt->ui.sbTxOutFilterFreqDig->value());
            band.setY(-pOpt->ui.sbTxInFilterFreqDig->value());
            break;
        case USB:
        case CWU:
            band.setX(pOpt->ui.sbTxInFilterFreqSsb->value());
            band.setY(pOpt->ui.sbTxOutFilterFreqSsb->value());
            break;
        case DIGU:
            band.setX(pOpt->ui.sbTxInFilterFreqDig->value());
            band.setY(pOpt->ui.sbTxOutFilterFreqDig->value());
            break;
        case DSB:
        case AM:
        case SAM:
            band.setX(-pOpt->ui.sbTxOutFilterFreqAm->value());
            band.setY(pOpt->ui.sbTxOutFilterFreqAm->value());
            break;
        case FMN:
            band.setX(-pOpt->ui.sbTxOutFilterFreqFmn->value());
            band.setY(pOpt->ui.sbTxOutFilterFreqFmn->value());
            break;
        case FDV:               // FreeDV: the band of its mode
        {
            int lo, hi;
            fdvTxBand(&lo, &hi);
            band.setX(lo);
            band.setY(hi);
            break;
        }
        case DRM:
            band.setY(5000.0);
            band.setX(-5000.0);
            break;
        default:
            break;
        }
        double high = band.y();
        double low = band.x();
        pGraph->pGl->SetTxBandFilter(low, high);
    }
}

void MicronSDR::MainFreqChange(int Freq)
{
    pMnFudTimer->stop();
    pMnFudTimer->start(1000);
    FilterPosFreq = pGraph->pGl->GetFilter();
    int DdsFreq = Freq - FilterPosFreq;
    // centre and receiver offset at once: RX0 = Freq, never a mix of old and new values
    pSdrCtrl->setRxTuning(DdsFreq, FilterPosFreq);
    pMem->setCentralFreq(DdsFreq);
    // band (band buttons, band settings) by the receiver frequency, not the panorama centre;
    // the band edges from the band plan (hamBandOf); 2 m / 70 cm (not in the band plan) as before
    if(bandLiveBusy)
    {
        // selectBand(BAND_LIVE) is tuning: the intermediate frequencies (the panorama centre
        // is set before the receiver offset) must not switch the band, load a frequency group
        // memory or overwrite the band frequency - they replaced the saved mode and filters
        emit TuneChanged(Freq);
        return;
    }
    {
        int band = hamBandOf(Freq);
        if(band < 0)
        {
            if(Freq >= BPF2_START && Freq <= BPF2_END)
                band = BAND2M;
            else if(Freq >= BPF07_START && Freq <= BPF07_END)
                band = BAND07M;
            else
                band = BANDGEN;
        }
        if(CurrentBandIndex != band)
        {
            OptBands[band].MainFreq = Freq;
            selectBand(band, BAND_CROSS);       // no retuning, nothing saved to the band memory
            pBandBut->button(band)->setChecked(true);
        }
    }
    // another band (amateur, broadcast) or GEN by tuning: its memory (mode, filters, Step, ATT)
    applyBandZone(Freq);
    updateBandButtons();
    OptBands[CurrentBandIndex].MainFreq = Freq;
    emit TuneChanged(Freq);
}

void MicronSDR::OnAmCarrier(int Val)
{
    dspTx()->SetTxCarrierLevel(Val*0.005);
}

void MicronSDR::paramForCalibration()
{
}

void MicronSDR::ChangeValcoder(int val)
{
    if(txFreqLocked() || ftOn)
        return;                         // no frequency change during the transmission
    if(ui->pbLock->isChecked())
        return;

    int Index =  pMenuStep->actions().indexOf(pAgStep->checkedAction());
    int StepFreq = 0;
    int IntStepFreq = 0;
    switch(Index)
    {
    case 0:
        StepFreq = 1*val;
        IntStepFreq = 1;
        break;
    case 1:
        StepFreq = 5*val;
        IntStepFreq = 5;
        break;
    case 2:
        StepFreq = 10*val;
        IntStepFreq = 10;
        break;
    case 3:
        StepFreq = 25*val;
        IntStepFreq = 25;
        break;
    case 4:
        StepFreq = 50*val;
        IntStepFreq = 50;
        break;
    case 5:
        StepFreq = 100*val;
        IntStepFreq = 100;
        break;
    case 6:
        StepFreq = 250*val;
        IntStepFreq = 250;
        break;
    case 7:
        StepFreq = 500*val;
        IntStepFreq = 500;
        break;
    case 8:
        StepFreq = 1000*val;
        IntStepFreq = 1000;
        break;
    case 9:
        StepFreq = 5000*val;
        IntStepFreq = 5000;
        break;
    case 10:
        StepFreq = 10000*val;
        IntStepFreq = 10000;
        break;
    case 11:
        StepFreq = 25000*val;
        IntStepFreq = 25000;
        break;
    case 12:
        StepFreq = 50000*val;
        IntStepFreq = 50000;
        break;
    case 13:
        StepFreq = 100000*val;
        IntStepFreq = 100000;
        break;
    case 14:
        StepFreq = 250000*val;
        IntStepFreq = 250000;
        break;
    case 15:
        StepFreq = 500000*val;
        IntStepFreq = 500000;
        break;
    case 16:
        StepFreq = 1000000*val;
        IntStepFreq = 1000000;
        break;
    case 17:
        StepFreq = 5000000*val;
        IntStepFreq = 5000000;
        break;
    case 18:
        StepFreq = 10000000*val;
        IntStepFreq = 10000000;
        break;
    default:
        StepFreq = 250*val;
        IntStepFreq = 250;
        break;
    }
    tuneDdsBy(StepFreq, IntStepFreq);
}

// Once a second (v307): a frequency of VFO A or VFO B off the grid of the step (Step), after a
// click on the panorama, a spot, CAT ..., is tuned to the nearest multiple of the step. Not while
// transmitting, with LOCK, in FT mode or while a mouse button is held (tuning by dragging).
void MicronSDR::snapFreqToStep()
{
    static const int steps[] = { 1, 5, 10, 25, 50, 100, 250, 500, 1000, 5000, 10000, 25000, 50000,
                                 100000, 250000, 500000, 1000000, 5000000, 10000000 };
    if(!pMenuStep || !pAgStep || !pGraph || !pVfoB)
        return;
    const int idx = pMenuStep->actions().indexOf(pAgStep->checkedAction());
    if(idx <= 0 || idx >= int(sizeof(steps) / sizeof(steps[0])))
        return;                             // 1 Hz (or none): every frequency is on the grid
    if(txFreqLocked() || ftOn || ui->pbLock->isChecked() || QApplication::mouseButtons() != Qt::NoButton)
        return;
    const int step = steps[idx];
    // the nearest multiple: the remainder from the lower one, up when it is half a step or more
    auto offGrid = [step](int f) {
        const int rem = f % step;           // the sign of f (C++)
        if(rem == 0)
            return 0;
        if(2 * qAbs(rem) >= step)
            return rem > 0 ? step - rem : -step - rem;
        return -rem;
    };
    // VFO A: v401 the filter (the receiver over the panorama) moves onto the grid, the panorama
    // stays (before: tuneDdsBy retuned the panorama under the filter - after a notch of the
    // wheel at the speed /2 the panorama jumped a half step a second later)
    const int dA = offGrid(FreqNum);
    if(dA != 0)
    {
        pGraph->pGl->SetFilter(pGraph->pGl->GetFilter() + dA);
        OnChangeFilterFreq(pGraph->pGl->GetFilter());
    }
    // VFO B
    const int fB = pVfoB->value();
    const int dB = offGrid(fB);
    if(dB != 0)
        pVfoB->setValue(qBound(-35000000, fB + dB, 35000000));
}

// Mouse wheel over the panorama: the panorama and the receiver move by hz (the Step times the
// wheel speed), on a grid of |hz|
void MicronSDR::OnWheelTuneHz(int hz)
{
    if(txFreqLocked() || ftOn)
        return;                         // no frequency change during the transmission
    if(ui->pbLock->isChecked() || hz == 0)
        return;
    if(rxFocus == 1 && rx2Running)
    {
        // the second receiver: VFO B to the grid of the step, then by the step
        int step = qAbs(hz);
        int f = pVfoB->value();
        f = (f / step) * step + hz;
        f = qBound(-35000000, f, 35000000);
        pVfoB->setValue(f);
        return;
    }
    tuneDdsBy(hz, qAbs(hz));
}

// The receiver to the grid of IntStepFreq, then by StepFreq; the filter offset stays
void MicronSDR::tuneDdsBy(int StepFreq, int IntStepFreq)
{
    int filter = pGraph->pGl->GetFilter();
    int freq = FreqNum - filter;
    int delta = filter + freq;
    delta /= IntStepFreq;
    delta *= IntStepFreq;
    delta -= filter;
    delta += StepFreq;
    // receiver -35 .. 35 MHz
    {
        int rxMax = (35000000 / IntStepFreq) * IntStepFreq;
        int rx = qBound(-rxMax, delta + filter, rxMax);
        delta = rx - filter;
    }
    pGraph->pGl->SetDDSFreq(delta);
    pGraph->pGl->SetFilter(filter);
    OnChangeMainFreq(delta);
}

#ifdef Q_OS_WIN
bool MicronSDR::winEvent(MSG *msg,long *result)
{
    int msgType = msg->message;
    if(msgType == WM_DEVICECHANGE)
    {
        switch(msg->wParam)
        {
            case DBT_DEVNODES_CHANGED:
               pPanel->onWinEvent();
            break;
            case DBT_DEVICEREMOVECOMPLETE:
                pPanel->onWinEvent();
            break;
            default:
            break;
        }
    }
    return false;
}
#endif

int MicronSDR::MainStep()
{
    return pMenuStep->actions().indexOf(pAgStep->checkedAction());
}

int MicronSDR::MainMod()
{
    return pModeBut->checkedId();
}

int MicronSDR::MainAGC()
{
    return pMenuAgc->actions().indexOf(pAgAgc->checkedAction());
}

int MicronSDR::MainSmeter()
{
    return (int)dspRx()->CalculateMeters(SIGNAL_STRENGTH);
}

void MicronSDR::ChangeRxInputSignal(int index)
{
    RxInputSignal = index;
}

void MicronSDR::ChangeRxFreqSignal(int val)
{
    RxFreqSignal = val;
}

void MicronSDR::onBreakInDelay(int val)
{
    pOpt->ui.sbHangTime->setValue(val);         // -> sendKeyer
}

void MicronSDR::onBreakIn(int)
{
}

void MicronSDR::onCatTx()
{
    if(ui->pbMox->isChecked()) return;
    OnMox(true);
}

void MicronSDR::onCatRx()
{
    if(!ui->pbMox->isChecked()) return;
    OnMox(false);
}

void MicronSDR::ChangeTxInputSignal(int index)
{
    TxInputSignal = index;
    // TONE / 2 TONE: a clean test signal - no speech processing (EQ, leveler, CPDR, COMP, gate:
    // their gain riding on the two-tone envelope made intermodulation), the TX spectrum fast
    // (no 2.5 s average, no slow peak line)
    const bool test = (index == SINE || index == SINE_TWO_TONE);
    if(dspTxOpened)
        pDspTx->SetTxTest(test);
    if(pGraph)
        pGraph->pGl->setTxFast(test);
}

void MicronSDR::OnLineInGain(int Val)
{
    LineInGainScale = Val/100.0;
}

void MicronSDR::OnMicInGain(int Val)
{
    MicGainScale = qPow(10.0, pOpt->ui.sbMicInGain->value()/20.0);
}

void MicronSDR::SetTxFilter()
{
    QPoint band;
    switch(txModeNow())         // the mode of the receiver the transmitter is on
    {
    case LSB:
        band.setX(-pOpt->ui.sbTxOutFilterFreqSsb->value());
        band.setY(-pOpt->ui.sbTxInFilterFreqSsb->value());
        break;
    case CWL:
        band.setX(-3000);
        band.setY(0);
        break;
    case DIGL:
        band.setX(-pOpt->ui.sbTxOutFilterFreqDig->value());
        band.setY(-pOpt->ui.sbTxInFilterFreqDig->value());
        break;
    case USB:
        band.setX(pOpt->ui.sbTxInFilterFreqSsb->value());
        band.setY(pOpt->ui.sbTxOutFilterFreqSsb->value());
        break;
    case CWU:
        band.setX(0);
        band.setY(3000);
        break;
    case DIGU:
        band.setX(pOpt->ui.sbTxInFilterFreqDig->value());
        band.setY(pOpt->ui.sbTxOutFilterFreqDig->value());
        break;
    case DSB:
    case AM:
    case SAM:
        band.setX(-pOpt->ui.sbTxOutFilterFreqAm->value());
        band.setY(pOpt->ui.sbTxOutFilterFreqAm->value());
        break;
    case FMN:
        band.setX(-pOpt->ui.sbTxOutFilterFreqFmn->value());
        band.setY(pOpt->ui.sbTxOutFilterFreqFmn->value());
        break;
    case FDV:                   // FreeDV: the TX band of its mode
    {
        int lo, hi;
        fdvTxBand(&lo, &hi);
        band.setX(lo);
        band.setY(hi);
        break;
    }
    case DRM:
        band.setY(5000.0);
        band.setX(-5000.0);
        break;
    default:
        break;
    }
    double high = band.y();
    double low = band.x();
    if(txModeNow() == FDV)
    {
        // FreeDV: the TX shade only while transmitting, as the TX filter
        int lo = 0, hi = 0;
        if(TrxMode == TX)
            fdvTxBand(&lo, &hi);
        pGraph->pGl->SetTxBandFilter(lo, hi);
    }
    else
        pGraph->pGl->SetTxBandFilter(low, high);
    dspTx()->SetFilter(low, high, 2048, TX);
    txBandLow = low;
    txBandHigh = high;
}

void MicronSDR::SetLockMode(bool state)
{
    ui->pbLSB->setEnabled(state);
    ui->pbUSB->setEnabled(state);
    ui->pbDSB->setEnabled(state);
    ui->pbAM->setEnabled(state);
    ui->pbSAM->setEnabled(state);
    ui->pbFMN->setEnabled(state);
    ui->pbCWU->setEnabled(state);
    ui->pbCWL->setEnabled(state);
    ui->pbFDV->setEnabled(state);
    ui->pbDIGL->setEnabled(state);
    ui->pbDIGU->setEnabled(state);
}

void MicronSDR::SetLockBand(bool state)
{
    ui->pb160M->setEnabled(state);
    ui->pb80M->setEnabled(state);
    ui->pb60M->setEnabled(state);
    ui->pb40M->setEnabled(state);
    ui->pb30M->setEnabled(state);
    ui->pb20M->setEnabled(state);
    ui->pb17M->setEnabled(state);
    ui->pb15M->setEnabled(state);
    ui->pb12M->setEnabled(state);
    ui->pb10M->setEnabled(state);
    ui->pb6M->setEnabled(state);
    if(pOpt->ui.chbXvtrxEnable->isChecked())
    {
        ui->pb2M->setEnabled(state);
        ui->pb07M->setEnabled(state);
    }
    else
    {
        ui->pb2M->setEnabled(false);
        ui->pb07M->setEnabled(false);
    }
    ui->pbGEN->setEnabled(state);
}

void MicronSDR::SetLockFilters(bool state)
{
    ui->pbF0->setEnabled(state);
    ui->pbF1->setEnabled(state);
    ui->pbF2->setEnabled(state);
    ui->pbF3->setEnabled(state);
    ui->pbF4->setEnabled(state);
    ui->pbF5->setEnabled(state);
    ui->pbF6->setEnabled(state);
    ui->pbF7->setEnabled(state);
    ui->pbF8->setEnabled(state);
}

void MicronSDR::SetMemUpFreq()
{
    if(txFreqLocked())
        return;                         // no frequency change during the transmission
    int tmp = pMem->SelectedRowIndex() + 1;
    if(tmp >= pMem->ui.twMem->rowCount())
        tmp = 0;
    pMem->SetAllocateRow(tmp);
}

void MicronSDR::SetMemDownFreq()
{
    if(txFreqLocked())
        return;                         // no frequency change during the transmission
    int tmp = pMem->SelectedRowIndex() - 1;
    if(tmp < 0)
        tmp = pMem->ui.twMem->rowCount() -1;
    pMem->SetAllocateRow(tmp);
}

void MicronSDR::SetEnableFreqPanel(bool state)
{
    ui->pbDg9->setEnabled(state);
    ui->pbDg8->setEnabled(state);
    ui->pbDg7->setEnabled(state);
    ui->pbDg6->setEnabled(state);
    ui->pbDg5->setEnabled(state);
    ui->pbDg4->setEnabled(state);
    ui->pbDg3->setEnabled(state);
    ui->pbDg2->setEnabled(state);
    ui->pbDg1->setEnabled(state);
    ui->pbDg0->setEnabled(state);
    ui->pushButton_15->setEnabled(state);
}

// Sound card calibration (50 Hz generator): removed from the options
void MicronSDR::calibrateSCard()
{
    CalibrateSoundCard = false;
}

void MicronSDR::endCalibrateCard()
{
    this->setEnabled(true);
    CalibrateSoundCard = false;
}

void MicronSDR::ChangedScardUotVoltage(double val)
{
    if(val < 0.001)
        val = 0.001;
    ScaleOutBuffSCard = NOMINAL_OUT_VOLTAGE/val;
}

void MicronSDR::ExControl(int Band, TRXMODE Mode)
{
    BYTE Ctrl = 0;
    if(Mode == TX)
    {
        if(pOpt->ui.chbExtCtrl->isChecked())
        {
            switch((BAND_MODE)Band)
            {
            case BAND160M:
                Ctrl = (pOpt->ui.chb160Tx1->isChecked()<<0)|(pOpt->ui.chb160Tx2->isChecked()<<1)|(pOpt->ui.chb160Tx3->isChecked()<<2)|(pOpt->ui.chb160Tx4->isChecked()<<3)|(pOpt->ui.chb160Tx5->isChecked()<<4)|(pOpt->ui.chb160Tx6->isChecked()<<5);
                break;
            case BAND80M:
                Ctrl = (pOpt->ui.chb80Tx1->isChecked()<<0)|(pOpt->ui.chb80Tx2->isChecked()<<1)|(pOpt->ui.chb80Tx3->isChecked()<<2)|(pOpt->ui.chb80Tx4->isChecked()<<3)|(pOpt->ui.chb80Tx5->isChecked()<<4)|(pOpt->ui.chb80Tx6->isChecked()<<5);
                break;
            case BAND60M:
                Ctrl = (pOpt->ui.chb60Tx1->isChecked()<<0)|(pOpt->ui.chb60Tx2->isChecked()<<1)|(pOpt->ui.chb60Tx3->isChecked()<<2)|(pOpt->ui.chb60Tx4->isChecked()<<3)|(pOpt->ui.chb60Tx5->isChecked()<<4)|(pOpt->ui.chb60Tx6->isChecked()<<5);
                break;
            case BAND40M:
                Ctrl = (pOpt->ui.chb40Tx1->isChecked()<<0)|(pOpt->ui.chb40Tx2->isChecked()<<1)|(pOpt->ui.chb40Tx3->isChecked()<<2)|(pOpt->ui.chb40Tx4->isChecked()<<3)|(pOpt->ui.chb40Tx5->isChecked()<<4)|(pOpt->ui.chb40Tx6->isChecked()<<5);
                break;
            case BAND30M:
                Ctrl = (pOpt->ui.chb30Tx1->isChecked()<<0)|(pOpt->ui.chb30Tx2->isChecked()<<1)|(pOpt->ui.chb30Tx3->isChecked()<<2)|(pOpt->ui.chb30Tx4->isChecked()<<3)|(pOpt->ui.chb30Tx5->isChecked()<<4)|(pOpt->ui.chb30Tx6->isChecked()<<5);
                break;
            case BAND20M:
                Ctrl = (pOpt->ui.chb20Tx1->isChecked()<<0)|(pOpt->ui.chb20Tx2->isChecked()<<1)|(pOpt->ui.chb20Tx3->isChecked()<<2)|(pOpt->ui.chb20Tx4->isChecked()<<3)|(pOpt->ui.chb20Tx5->isChecked()<<4)|(pOpt->ui.chb20Tx6->isChecked()<<5);
                break;
            case BAND17M:
                Ctrl = (pOpt->ui.chb17Tx1->isChecked()<<0)|(pOpt->ui.chb17Tx2->isChecked()<<1)|(pOpt->ui.chb17Tx3->isChecked()<<2)|(pOpt->ui.chb17Tx4->isChecked()<<3)|(pOpt->ui.chb17Tx5->isChecked()<<4)|(pOpt->ui.chb17Tx6->isChecked()<<5);
                break;
            case BAND15M:
                Ctrl = (pOpt->ui.chb15Tx1->isChecked()<<0)|(pOpt->ui.chb15Tx2->isChecked()<<1)|(pOpt->ui.chb15Tx3->isChecked()<<2)|(pOpt->ui.chb15Tx4->isChecked()<<3)|(pOpt->ui.chb15Tx5->isChecked()<<4)|(pOpt->ui.chb15Tx6->isChecked()<<5);
                break;
            case BAND12M:
                Ctrl = (pOpt->ui.chb12Tx1->isChecked()<<0)|(pOpt->ui.chb12Tx2->isChecked()<<1)|(pOpt->ui.chb12Tx3->isChecked()<<2)|(pOpt->ui.chb12Tx4->isChecked()<<3)|(pOpt->ui.chb12Tx5->isChecked()<<4)|(pOpt->ui.chb12Tx6->isChecked()<<5);
                break;
            case BAND10M:
                Ctrl = (pOpt->ui.chb10Tx1->isChecked()<<0)|(pOpt->ui.chb10Tx2->isChecked()<<1)|(pOpt->ui.chb10Tx3->isChecked()<<2)|(pOpt->ui.chb10Tx4->isChecked()<<3)|(pOpt->ui.chb10Tx5->isChecked()<<4)|(pOpt->ui.chb10Tx6->isChecked()<<5);
                break;
            case BAND6M:
                Ctrl = (pOpt->ui.chb6Tx1->isChecked()<<0)|(pOpt->ui.chb6Tx2->isChecked()<<1)|(pOpt->ui.chb6Tx3->isChecked()<<2)|(pOpt->ui.chb6Tx4->isChecked()<<3)|(pOpt->ui.chb6Tx5->isChecked()<<4)|(pOpt->ui.chb6Tx6->isChecked()<<5);
                break;
            case BAND2M:
                Ctrl = (pOpt->ui.chb2Tx1->isChecked()<<0)|(pOpt->ui.chb2Tx2->isChecked()<<1)|(pOpt->ui.chb2Tx3->isChecked()<<2)|(pOpt->ui.chb2Tx4->isChecked()<<3)|(pOpt->ui.chb2Tx5->isChecked()<<4)|(pOpt->ui.chb2Tx6->isChecked()<<5);
                break;
            case BAND07M:
                Ctrl = (pOpt->ui.chb07Tx1->isChecked()<<0)|(pOpt->ui.chb07Tx2->isChecked()<<1)|(pOpt->ui.chb07Tx3->isChecked()<<2)|(pOpt->ui.chb07Tx4->isChecked()<<3)|(pOpt->ui.chb07Tx5->isChecked()<<4)|(pOpt->ui.chb07Tx6->isChecked()<<5);
                break;
            default:
                break;
            }
        }
        if(paOn)
            Ctrl |= 1<<6;
    }
    else
    {
        if(pOpt->ui.chbExtCtrl->isChecked())
        {
            switch((BAND_MODE)Band)
            {
            case BAND160M:
                Ctrl = (pOpt->ui.chb160Rx1->isChecked()<<0)|(pOpt->ui.chb160Rx2->isChecked()<<1)|(pOpt->ui.chb160Rx3->isChecked()<<2)|(pOpt->ui.chb160Rx4->isChecked()<<3)|(pOpt->ui.chb160Rx5->isChecked()<<4)|(pOpt->ui.chb160Rx6->isChecked()<<5);
                break;
            case BAND80M:
                Ctrl = (pOpt->ui.chb80Rx1->isChecked()<<0)|(pOpt->ui.chb80Rx2->isChecked()<<1)|(pOpt->ui.chb80Rx3->isChecked()<<2)|(pOpt->ui.chb80Rx4->isChecked()<<3)|(pOpt->ui.chb80Rx5->isChecked()<<4)|(pOpt->ui.chb80Rx6->isChecked()<<5);
                break;
            case BAND60M:
                Ctrl = (pOpt->ui.chb60Rx1->isChecked()<<0)|(pOpt->ui.chb60Rx2->isChecked()<<1)|(pOpt->ui.chb60Rx3->isChecked()<<2)|(pOpt->ui.chb60Rx4->isChecked()<<3)|(pOpt->ui.chb60Rx5->isChecked()<<4)|(pOpt->ui.chb60Rx6->isChecked()<<5);
                break;
            case BAND40M:
                Ctrl = (pOpt->ui.chb40Rx1->isChecked()<<0)|(pOpt->ui.chb40Rx2->isChecked()<<1)|(pOpt->ui.chb40Rx3->isChecked()<<2)|(pOpt->ui.chb40Rx4->isChecked()<<3)|(pOpt->ui.chb40Rx5->isChecked()<<4)|(pOpt->ui.chb40Rx6->isChecked()<<5);
                break;
            case BAND30M:
                Ctrl = (pOpt->ui.chb30Rx1->isChecked()<<0)|(pOpt->ui.chb30Rx2->isChecked()<<1)|(pOpt->ui.chb30Rx3->isChecked()<<2)|(pOpt->ui.chb30Rx4->isChecked()<<3)|(pOpt->ui.chb30Rx5->isChecked()<<4)|(pOpt->ui.chb30Rx6->isChecked()<<5);
                break;
            case BAND20M:
                Ctrl = (pOpt->ui.chb20Rx1->isChecked()<<0)|(pOpt->ui.chb20Rx2->isChecked()<<1)|(pOpt->ui.chb20Rx3->isChecked()<<2)|(pOpt->ui.chb20Rx4->isChecked()<<3)|(pOpt->ui.chb20Rx5->isChecked()<<4)|(pOpt->ui.chb20Rx6->isChecked()<<5);
                break;
            case BAND17M:
                Ctrl = (pOpt->ui.chb17Rx1->isChecked()<<0)|(pOpt->ui.chb17Rx2->isChecked()<<1)|(pOpt->ui.chb17Rx3->isChecked()<<2)|(pOpt->ui.chb17Rx4->isChecked()<<3)|(pOpt->ui.chb17Rx5->isChecked()<<4)|(pOpt->ui.chb17Rx6->isChecked()<<5);
                break;
            case BAND15M:
                Ctrl = (pOpt->ui.chb15Rx1->isChecked()<<0)|(pOpt->ui.chb15Rx2->isChecked()<<1)|(pOpt->ui.chb15Rx3->isChecked()<<2)|(pOpt->ui.chb15Rx4->isChecked()<<3)|(pOpt->ui.chb15Rx5->isChecked()<<4)|(pOpt->ui.chb15Rx6->isChecked()<<5);
                break;
            case BAND12M:
                Ctrl = (pOpt->ui.chb12Rx1->isChecked()<<0)|(pOpt->ui.chb12Rx2->isChecked()<<1)|(pOpt->ui.chb12Rx3->isChecked()<<2)|(pOpt->ui.chb12Rx4->isChecked()<<3)|(pOpt->ui.chb12Rx5->isChecked()<<4)|(pOpt->ui.chb12Rx6->isChecked()<<5);
                break;
            case BAND10M:
                Ctrl = (pOpt->ui.chb10Rx1->isChecked()<<0)|(pOpt->ui.chb10Rx2->isChecked()<<1)|(pOpt->ui.chb10Rx3->isChecked()<<2)|(pOpt->ui.chb10Rx4->isChecked()<<3)|(pOpt->ui.chb10Rx5->isChecked()<<4)|(pOpt->ui.chb10Rx6->isChecked()<<5);
                break;
            case BAND6M:
                Ctrl = (pOpt->ui.chb6Rx1->isChecked()<<0)|(pOpt->ui.chb6Rx2->isChecked()<<1)|(pOpt->ui.chb6Rx3->isChecked()<<2)|(pOpt->ui.chb6Rx4->isChecked()<<3)|(pOpt->ui.chb6Rx5->isChecked()<<4)|(pOpt->ui.chb6Rx6->isChecked()<<5);
                break;
            case BAND2M:
                Ctrl = (pOpt->ui.chb2Rx1->isChecked()<<0)|(pOpt->ui.chb2Rx2->isChecked()<<1)|(pOpt->ui.chb2Rx3->isChecked()<<2)|(pOpt->ui.chb2Rx4->isChecked()<<3)|(pOpt->ui.chb2Rx5->isChecked()<<4)|(pOpt->ui.chb2Rx6->isChecked()<<5);
                break;
            case BAND07M:
                Ctrl = (pOpt->ui.chb07Rx1->isChecked()<<0)|(pOpt->ui.chb07Rx2->isChecked()<<1)|(pOpt->ui.chb07Rx3->isChecked()<<2)|(pOpt->ui.chb07Rx4->isChecked()<<3)|(pOpt->ui.chb07Rx5->isChecked()<<4)|(pOpt->ui.chb07Rx6->isChecked()<<5);
                break;
            default:
                break;
            }
        }
    }
    pSdrCtrl->SetExtCtrl(Ctrl);
}

void MicronSDR::ChangeSwapLineIn(int val)
{
    bSwapLineIn = (bool)val;
}

void MicronSDR::ChangeSwapLineOut(int val)
{
    bSwapLineOut = (bool)val;
}

void MicronSDR::SMeterClosed()
{
    ui->pbSm->setChecked(false);
}

void MicronSDR::onSm2mCorr(double val)
{
    smeter2mCorr = val;
}

void MicronSDR::onSm07mCorr(double val)
{
    smeter07mCorr = val;
}

void MicronSDR::PowerCorrect160(int Val)
{
    powerPct[BAND160M] = qBound(0, Val, 100);
    updateTxLevel();
}

void MicronSDR::PowerCorrect80(int Val)
{
    powerPct[BAND80M] = qBound(0, Val, 100);
    updateTxLevel();
}

void MicronSDR::PowerCorrect60(int Val)
{
    powerPct[BAND60M] = qBound(0, Val, 100);
    updateTxLevel();
}

void MicronSDR::PowerCorrect40(int Val)
{
    powerPct[BAND40M] = qBound(0, Val, 100);
    updateTxLevel();
}

void MicronSDR::PowerCorrect30(int Val)
{
    powerPct[BAND30M] = qBound(0, Val, 100);
    updateTxLevel();
}

void MicronSDR::PowerCorrect20(int Val)
{
    powerPct[BAND20M] = qBound(0, Val, 100);
    updateTxLevel();
}

void MicronSDR::PowerCorrect17(int Val)
{
    powerPct[BAND17M] = qBound(0, Val, 100);
    updateTxLevel();
}

void MicronSDR::PowerCorrect15(int Val)
{
    powerPct[BAND15M] = qBound(0, Val, 100);
    updateTxLevel();
}

void MicronSDR::PowerCorrect12(int Val)
{
    powerPct[BAND12M] = qBound(0, Val, 100);
    updateTxLevel();
}

void MicronSDR::PowerCorrect10(int Val)
{
    powerPct[BAND10M] = qBound(0, Val, 100);
    updateTxLevel();
}

void MicronSDR::PowerCorrect6(int Val)
{
    powerPct[BAND6M] = qBound(0, Val, 100);
    updateTxLevel();
}

void MicronSDR::PowerCorrect2(int Val)
{
    powerPct[BAND2M] = qBound(0, Val, 100);
    updateTxLevel();
}

void MicronSDR::PowerCorrect07(int Val)
{
    powerPct[BAND07M] = qBound(0, Val, 100);
    updateTxLevel();
}

// the error of the reference (Hz at 76.8 MHz, +: high) <-> the coefficient of the frequencies sent
// to the device: the device makes f x (REF + d) / REF, so it is told f x REF / (REF + d)
double MicronSDR::refToCoeff(double refHz)
{
    return CAL_REF_HZ / (CAL_REF_HZ + refHz);
}

double MicronSDR::coeffToRef(double coeff)
{
    return coeff > 0.0 ? CAL_REF_HZ * (1.0 / coeff - 1.0) : 0.0;
}

void MicronSDR::ChangedCalibrateNum(double refHz)
{
    CalibrateFreq = refToCoeff(refHz);
    pSdrCtrl->SetDdsCalibrate(CalibrateFreq);
    OnChangeStationFreq(FreqNum);
}

void MicronSDR::OnTune()
{
    if(isCwNow())
    {
        // CW: TONE = MOX + the key down (UCP 47); the carrier comes from the device, the power
        // is the Tone level
        if(ui->pbTone->isChecked())
        {
            ui->pbMox->setChecked(true);
            txPcRequest();
            if(TrxMode != TX)
            {
                ui->pbTone->setChecked(false);
                ui->pbMox->setChecked(false);
                return;
            }
            StateTone = true;
            pSdrCtrl->setCwKey(true);
        }
        else
        {
            StateTone = false;
            pSdrCtrl->setCwKey(comKey || macroKey.load());     // the key up first, then the PTT
            ui->pbMox->setChecked(false);
            txPcRequest();
        }
        updateTxLevel();
        return;
    }
    int Mode = pModeBut->checkedId();
    if((Mode == CWL) || (Mode == CWU) || (Mode == DIGL) || (Mode == DIGU) || (Mode == FDV) || pOpt->ui.chbVacEnable->isChecked())
    {
        pVoiceRec->Stop();
        ui->pbVoicePlay->setEnabled(false);
        ui->pbVoiceRec->setEnabled(false);
    }
    else
    {
        ui->pbVoicePlay->setEnabled(true);
        ui->pbVoiceRec->setEnabled(true);
    }
    // TONE: the tone in the mode as it is (LSB stays LSB: the tone under the TX band); only
    // 2 TONE takes USB for its test
    Mode = txModeNow();
    if(ui->pbTone->isChecked())
    {
        ui->pbMox->setChecked(true);
        LastToneFilterLow = pOpt->ui.sbTxInFilterFreqSsb->value();
        LastToneFilterHigh = pOpt->ui.sbTxOutFilterFreqSsb->value();
        txPcRequest();                  // TX started by the PC (MOX/TONE logic)
        if(TrxMode != TX)
        {
            ui->pbTone->setChecked(false);
            ui->pbMox->setChecked(false);
            testModeRestore();
            return;
        }
        switch(Mode)
        {
        case USB:
        case DIGU:
            RxFreqSignal = 1000.0;
            dspTx()->SetFilter(RxFreqSignal - 100, RxFreqSignal + 100, 2048, TX);
            break;

        case CWU:
            RxFreqSignal = ui->slPitch->value();
            dspTx()->SetFilter(RxFreqSignal - 100, RxFreqSignal + 100, 2048, TX);
            break;
        case LSB:
        case DIGL:
            RxFreqSignal = 1000.0;
            dspTx()->SetFilter(-RxFreqSignal - 100, -RxFreqSignal + 100, 2048, TX);
            break;
        case CWL:
            RxFreqSignal = ui->slPitch->value();
            dspTx()->SetFilter(-RxFreqSignal - 100, -RxFreqSignal + 100, 2048, TX);
            break;
        case DSB:
        case AM:
        case SAM:
        case FMN:
            RxFreqSignal = 1000.0;
            dspTx()->SetFilter(RxFreqSignal - 100, RxFreqSignal + 100, 2048, TX);
            break;
        default:
            break;
        }
        ChangeTxInputSignal(SINE);
        StateTone = true;
    }
    else
    {
        RxFreqSignal = 1000.0;
        ui->pbMox->setChecked(false);
        ChangeTxInputSignal(RADIO);
        txPcRequest();
        StateTone = false;
        testModeRestore();
    }
    updateTxLevel();                // TONE level / Drive
}

void MicronSDR::OnPanChangeBand(int Val)
{
    if(txFreqLocked())
        return;                         // no frequency change during the transmission
    if(ui->pbLock->isChecked())
        return;

    int Band = CurrentBandIndex + Val;
    if(Band > 13)
        Band = 0;
    if(Band < 0)
        Band = 13;
    OnChangeBand(Band);
}

void MicronSDR::OnPanChangeMode(int Val)
{
    if(timerClickMode.getMilliSeconds() < 100)
        return;
    timerClickMode.start();

    qDebug() << "MicronSDR: OnPanChangeMode( " << Val << " )";
    int Mode = pModeBut->checkedId();
    switch((SDRMODE)Mode)
    {
    case LSB:
        if(Val > 0)
            Mode = USB;
        else
            Mode = FDV;
        break;
    case USB:
        if(Val > 0)
            Mode = CWL;
        else
            Mode = LSB;
        break;
    case DSB:
        if(Val > 0)
            Mode = AM;
        else
            Mode = CWU;
        break;
    case CWL:
        if(Val > 0)
            Mode = CWU;
        else
            Mode = USB;
        break;
    case CWU:
        if(Val > 0)
            Mode = AM;              // DSB removed
        else
            Mode = CWL;
        break;
    case FMN:
        if(Val > 0)
            Mode = DIGL;
        else
            Mode = SAM;
        break;
    case AM:
        if(Val > 0)
            Mode = SAM;
        else
            Mode = CWU;             // DSB removed
        break;
    case DIGU:
        if(Val > 0)
            Mode = FDV;
        else
            Mode = DIGL;
        break;
    case FDV:			// the last mode (DRM removed)
        if(Val > 0)
            Mode = LSB;
        else
            Mode = DIGU;
        break;
    case DIGL:
        if(Val > 0)
            Mode = DIGU;
        else
            Mode = FMN;
        break;
    case SAM:
        if(Val > 0)
            Mode = FMN;
        else
            Mode = AM;
        break;
    default:
        if(Val > 0)
            Mode = USB;
        else
            Mode = LSB;
        break;
    }
    OnChangeMode(Mode);
}

void MicronSDR::OnPanChangeFilter(int Val)
{
    if(timerClickFilter.getMilliSeconds() < 100)
        return;
    timerClickFilter.start();

    int Index = pFiltBut->checkedId();
    Index += Val;
    if(Index > 8)
        Index = 0;
    if(Index < 0)
        Index = 8;
    OnChangeFilter(Index);
}

void MicronSDR::OnPanChangeAgc(int Val)
{
    int Index = pAgAgc->actions().indexOf(pAgAgc->checkedAction());
    Index += Val;
    if(Index > 4)
        Index = 0;
    if(Index < 0)
        Index = 4;
    pMenuAgc->actions().at(Index)->setChecked(true);
    OnAgcChanged(pMenuAgc->actions().at(Index));
}

void MicronSDR::OnPanChangePreamp(int Val)
{
    // 0..3 (-30 .. 0 dB) and Auto (index 5); the former +10 dB (4) is the LNA button now
    static const int order[5] = { 0, 1, 2, 3, ATT_AUTO_INDEX };
    int cur = preampActs.indexOf(pAgPreamp->checkedAction());
    int pos = 0;
    for(int k = 0; k < 5; k++)
        if(order[k] == cur)
            pos = k;
    pos = ((pos + Val) % 5 + 5) % 5;
    int Index = order[pos];
    preampActs.at(Index)->setChecked(true);
    OnPreampChanged(preampActs.at(Index));
}

void MicronSDR::OnPanChangeStep(int Val)
{
    int Index = pAgStep->actions().indexOf(pAgStep->checkedAction());
    Index += Val;
    if(Index > 18)
        Index = 0;
    if(Index < 0)
        Index = 18;
    pMenuStep->actions().at(Index)->setChecked(true);
    OnStepChanged(pMenuStep->actions().at(Index));
}

void MicronSDR::OnPanChangeBin()
{
    OnBin(!ui->pbBin->isChecked());
}

void MicronSDR::OnPanChangeNr()
{
    OnNr(!ui->pbNr->isChecked());
}

void MicronSDR::OnPanChangeAnf()
{
    OnAnf(!ui->pbAnf->isChecked());
}

void MicronSDR::OnPanChangeNb()
{
    OnNb(!ui->pbNb->isChecked());
}

void MicronSDR::OnPanChangeNb2()
{
    OnNb2(!ui->pbNb2->isChecked());
}

void MicronSDR::OnPanChangeLock()
{
    OnLock(!ui->pbLock->isChecked());
}

void MicronSDR::OnPanChangeMemory(int val)
{
    if(txFreqLocked())
        return;                         // no frequency change during the transmission
    if(timerClickMem.getMilliSeconds() < 100)
        return;

    timerClickMem.start();
    if(val > 0)
        SetMemUpFreq();
    else if(val < 0)
        SetMemDownFreq();
}

void MicronSDR::OnPanChangeSqlState()
{
    OnSql(!ui->pbSql->isChecked());
}

void MicronSDR::OnPanChangePa()
{
    OnPaOn(!paOn);
}

void MicronSDR::OnPanChangeStation(int val)
{
    if(val > 0)
        OnMnNext();
    else if(val < 0)
        OnMnPrev();
}

void MicronSDR::OnPanChangeMute()
{
    if(ui->pbMute->isChecked())
        ui->pbMute->setChecked(false);
    else
        ui->pbMute->setChecked(true);
    OnMute(ui->pbMute->isChecked());
}

void MicronSDR::OnPanChangeStart()
{
    OnStart(!ui->pbStart->isChecked());
}

void MicronSDR::OnPanVolume(int Val)
{
    int Vol = ui->slVol->value();
    Vol += Val;
    if(Vol > 100)
        Vol = 100;
    if(Vol < 0)
        Vol = 0;
    ui->slVol->setValue(Vol);           // the sound card or the codec (what VOL sets)
}

void MicronSDR::OnPanMicGain(int Val)
{
    int Vol = ui->slMic->value();
    Vol += Val;
    if(Vol > 70)
        Vol = 70;
    if(Vol < 0)
        Vol = 0;
    OnMic(Vol);
}

void MicronSDR::OnPanSquelch(int Val)
{
    int SqlVal = ui->slSql->value();
    SqlVal += Val;
    if(SqlVal > 0)
        SqlVal = 0;
    if(SqlVal < -160)
        SqlVal = -160;
    OnSql(SqlVal);
}

void MicronSDR::OnPanFilterHigh(int Val)
{
    if(timerChangePanelFilterHigh.getMilliSeconds() < 10)
        return;
    timerChangePanelFilterHigh.start();
    double Low, High;
    pGraph->pGl->GetBandFilter(Low, High);
    High += Val;
    if(High < Low)
        High = Low + 20;
    pGraph->pGl->SetBandFilter(Low, High);
    OnChangeHighFilterFreq(High);
}

void MicronSDR::OnPanFilterLow(int Val)
{
    if(timerChangePanelFilterLow.getMilliSeconds() < 10)
        return;
    timerChangePanelFilterLow.start();
    double Low, High;
    pGraph->pGl->GetBandFilter(Low, High);
    Low += Val;
    if(High < Low)
        Low = High - 20;
    pGraph->pGl->SetBandFilter(Low, High);
    OnChangeLowFilterFreq(Low);
}

void MicronSDR::OnPanFilterWidth(int Val)
{
    if(timerChangePanelFilterWidth.getMilliSeconds() < 10)
        return;
    timerChangePanelFilterWidth.start();
    double Low, High;
    float Tmp = Val/2.0f;
    pGraph->pGl->GetBandFilter(Low, High);
    double centre = (High - Low) / 2.0;
    Low -= Tmp;
    High += Tmp;
    if(High < Low)
    {
        Low = centre - 20.0;
        High = centre + 20.0;
    }
    else if(qAbs(High - Low) < 20.0)
    {
        Low = High - Low;
        High = High - Low;
        Low -= 10.0;
        High += 10.0;
    }
    pGraph->pGl->SetBandFilter(Low, High);
    OnChangeHighFilterFreq(High);
    OnChangeLowFilterFreq(Low);
}

void MicronSDR::OnPanFilterShift(int Val)
{
    if(timerChangePanelFilterShift.getMilliSeconds() < 10)
        return;
    timerChangePanelFilterShift.start();
    double Low, High;
    pGraph->pGl->GetBandFilter(Low, High);
    Low += Val;
    High += Val;
    pGraph->pGl->SetBandFilter(Low, High);
    OnChangeHighFilterFreq(High);
    OnChangeLowFilterFreq(Low);
}

void MicronSDR::OnPanDrive(int Val)
{
    int Drv = ui->slDrive->value();
    Drv += Val*20;
    if(Drv > ui->slDrive->maximum())
        Drv = ui->slDrive->maximum();
    if(Drv < ui->slDrive->minimum())
        Drv = ui->slDrive->minimum();
    OnDrive(Drv);
}

void MicronSDR::OnPanIF(int Val)
{
    if(timerChangePanelIF.getMilliSeconds() < 10)
        return;
    timerChangePanelIF.start();
    if(ui->pbLock->isChecked())
        return;
    int FiltFreq = pGraph->pGl->GetFilter();
    int MFreq = 0;
    int Index =  pMenuStep->actions().indexOf(pAgStep->checkedAction());
    int StepFreq = 0;
    switch(Index)
    {
    case 0:
        StepFreq = 1;
        break;
    case 1:
        StepFreq = 5;
        break;
    case 2:
        StepFreq = 10;
        break;
    case 3:
        StepFreq = 25;
        break;
    case 4:
        StepFreq = 50;
        break;
    case 5:
        StepFreq = 100;
        break;
    case 6:
        StepFreq = 250;
        break;
    case 7:
        StepFreq = 500;
        break;
    case 8:
        StepFreq = 1000;
        break;
    case 9:
        StepFreq = 5000;
        break;
    case 10:
        StepFreq = 10000;
        break;
    case 11:
        StepFreq = 25000;
        break;
    case 12:
        StepFreq = 50000;
        break;
    case 13:
        StepFreq = 100000;
        break;
    case 14:
        StepFreq = 250000;
        break;
    case 15:
        StepFreq = 500000;
        break;
    case 16:
        StepFreq = 1000000;
        break;
    case 17:
        StepFreq = 5000000;
        break;
    case 18:
        StepFreq = 10000000;
        break;
    default:
        StepFreq = 50;
        break;
    }
    int step = Val*StepFreq;
    FiltFreq += step;
    MFreq = FiltFreq + pGraph->pGl->GetDDSFreq();
    MFreq /= StepFreq;
    MFreq *= StepFreq;
    FiltFreq = MFreq - pGraph->pGl->GetDDSFreq();
    int sr = (int)pOpt->getSampleRate()/2;
    if(FiltFreq > sr)
        FiltFreq = sr;
    else if(FiltFreq < -sr)
        FiltFreq = -sr;
    pGraph->pGl->SetFilter(FiltFreq);
    OnChangeFilterFreq(FiltFreq);
}

void MicronSDR::OnPanRfGain(int Val)
{
    onRfSlider(qBound((int)RF_ATT_MIN, ui->slAgc->value() + Val, 0));   // as a hand move
}

void MicronSDR::OnPanZoom(int Val)
{
    pGraph->pGl->SetScaleGrid(pGraph->pGl->GetScaleGrid() + Val);
}

void MicronSDR::OnIF(int Val)
{
    if((Val > ((int)pOpt->getSampleRate()/2)))
        Val = pOpt->getSampleRate()/2 - 1000;
    else if((Val < -((int)pOpt->getSampleRate()/2)))
        Val = 1000-pOpt->getSampleRate()/2;

    pGraph->pGl->SetFilter(Val);
    OnChangeFilterFreq(Val);
}

void MicronSDR::OnChangePreamp(int Val)
{
    const int last = preampActs.size() - 1;    // 0..3, Auto (4 = the former +10 dB: 0 dB + LNA)
    if(Val > last)
        Val = 0;
    else if(Val < 0)
        Val = last;
    preampActs.at(Val)->setChecked(true);
    OnPreampChanged(preampActs.at(Val));
}

void MicronSDR::OnSplit(bool stat)
{
    if(!stat)
    {
        if(!ui->pbVfoA->isChecked())
        {
            ui->pbVfoA->setChecked(true);
            OnSwitchVfo(0);
        }
    }
    else
    {
        if(!ui->pbVfoB->isChecked())
        {
            ui->pbVfoB->setChecked(true);
            OnSwitchVfo(1);
        }
    }
}

void MicronSDR::OnAtoB()
{
    if(txFreqLocked())
        return;                         // no frequency change during the transmission
    if((pGraph->pGl->GetDDSFreq() + pGraph->pGl->GetFilter()) <= 65000000)
    {
        vfoBVal[numBandVfoB] = pVfoB->value();
        numBandVfoB = 0;
        pVfoB->setMinValue(0);
        pVfoB->setMaxValue(65000000);

        pVfoB->setValue(FreqNum + pGraph->pGl->GetPitch());
        OnVfoBChanged(pVfoB->value());
    }
    else if(((pGraph->pGl->GetDDSFreq() + pGraph->pGl->GetFilter()) <= BPF2_END) && ((pGraph->pGl->GetDDSFreq() + pGraph->pGl->GetFilter()) >= BPF2_START))
    {
        vfoBVal[numBandVfoB] = pVfoB->value();
        numBandVfoB = 1;
        pVfoB->setMinValue(BPF2_START);
        pVfoB->setMaxValue(BPF2_END);

        pVfoB->setValue(FreqNum + pGraph->pGl->GetPitch());
        OnVfoBChanged(pVfoB->value());
    }
    else if(((pGraph->pGl->GetDDSFreq() + pGraph->pGl->GetFilter()) <= BPF07_END) && ((pGraph->pGl->GetDDSFreq() + pGraph->pGl->GetFilter()) >= BPF07_START))
    {
        vfoBVal[numBandVfoB] = pVfoB->value();
        numBandVfoB = 2;
        pVfoB->setMinValue(BPF07_START);
        pVfoB->setMaxValue(BPF07_END);

        pVfoB->setValue(FreqNum + pGraph->pGl->GetPitch());
        OnVfoBChanged(pVfoB->value());
    }
}

void MicronSDR::OnAfromB()
{
    if(txFreqLocked())
        return;                         // no frequency change during the transmission
    SetFreq(pVfoB->value() - pGraph->pGl->GetPitch());
    MainFreqChange(pVfoB->value());
    pGraph->pGl->SetDDSFreq(FreqNum - pGraph->pGl->GetFilter());
    OnVfoBChanged(pVfoB->value());
}

void MicronSDR::OnAswapB()
{
    if(txFreqLocked())
        return;                         // no frequency change during the transmission
    qlonglong Val = FreqNum + pGraph->pGl->GetPitch();
    SetFreq(pVfoB->value() - pGraph->pGl->GetPitch());
    MainFreqChange(pVfoB->value());
    pGraph->pGl->SetDDSFreq(FreqNum - pGraph->pGl->GetFilter());
    pVfoB->setValue(Val);
    OnVfoBChanged(Val);
}

// Second receiver = device RX1 + second receiver DSP; RX1 is panned with its balance only while RX2 is on
void MicronSDR::OnRx2(bool stat)
{
    if(!pDsp2)
        stat = false;
    // the WB window has the device RX1: RX2 stays off while it is open (it comes back as it was
    // when the window closes); the window is shown
    if(stat && wbOpen())
    {
        stat = false;
        pWb->raise();
        pWb->activateWindow();
    }
    if(stat && !ensureDsp2())
        stat = false;
    // RX2 can be switched on only in an amateur band; it starts at its own memory of that band
    // (or at the RX1 frequency if the memory is empty or outside the band)
    if(stat)
    {
        int f1 = pGraph->pGl->GetDDSFreq() + pGraph->pGl->GetFilter();
        int b = hamBandOf(f1);
        if(b < 0)
            stat = false;
        else
        {
            int lo, hi;
            hamBandRange(b, lo, hi);
            int f2 = pVfoB->value();            // prepared already (band button, start)?
            if(hamBandOf(f2) != b)
            {
                f2 = rx2Mem[b];
                if(f2 < lo || f2 > hi)
                    f2 = f1;
            }
            disconnect(pVfoB, SIGNAL(valueChanged(int)), this, SLOT(OnVfoBChanged(int)));
            pVfoB->setValue(f2);
            connect(pVfoB, SIGNAL(valueChanged(int)), this, SLOT(OnVfoBChanged(int)));
            pGraph->pGl->SetFilter2(f2 - pGraph->pGl->GetDDSFreq());
            rx2Band = b;
        }
    }
    if(!stat && rx2Running)
    {
        saveRx2Mem();
        if(rxFocus == 1)
            setRxFocus(0);
    }
    ui->pbRx2->setChecked(stat);
    pGraph->pGl->Filter2On(stat);
    pDsp->setPanActive(stat);
    if(stat)
    {
        pDsp2->SetRx1Volume(ui->slRx2Vol->value());
        pDsp2->SetRx1Balance(ui->slRx2Bal->value());
    }
    pSdrCtrl->setRx2On(stat);
    rx2Running = stat;
    SetTxFilter();
    // RIT is not used with two receivers: off and inactive; back when RX2 is off
    if(stat)
        ui->pbRitOn->setChecked(false);
    bool ritOk = !stat && !ui->pbMox->isChecked();
    ui->pbRitOn->setEnabled(ritOk);
    ui->pbRitReset->setEnabled(ritOk);
    ui->sbRit->setEnabled(ritOk);
    if(stat)
    {
        // RX2 starts with its settings prepared for this band (band button / its last use here),
        // otherwise with a full copy of the RX1 settings; it becomes the active receiver
        int f1 = pGraph->pGl->GetDDSFreq() + pGraph->pGl->GetFilter();
        if(!rx2LiveValid || rx2LiveBand != rx2Band)
            captureMem(rxLive[1], f1);
        rx2LiveValid = true;
        rx2LiveBand = rx2Band;
        rx2BandKey = rx2Key(pVfoB->value());
        setRxFocus(1);
        retuneRx2();
    }
    updateRxFocusUi();
}

// ---- Active receiver ("focus"). The controls (mode, filter, AGC, NR/NB/ANF/BIN, SQL, Step,
// CW tone) always show and change the active receiver. The live state of the receiver that is
// not active is kept in rxLive[]; on a switch the active one is captured there and the other
// one is loaded into the controls (the same way a memory is loaded), and the DSP routing
// (dspRx) and the panorama (setRxFocus) follow.
void MicronSDR::setRxFocus(int r)
{
    if(r == 1 && !rx2Running)
        r = 0;
    if(r == rxFocus)
        return;
    qDebug() << "RX focus ->" << (r == 0 ? "RX1" : "RX2");
    int fOld = (rxFocus == 0) ? pGraph->pGl->GetDDSFreq() + pGraph->pGl->GetFilter() : pVfoB->value();
    captureMem(rxLive[rxFocus], fOld);
    rxFocus = r;
    pGraph->pGl->setRxFocus(r);
    applyLive(rxLive[r]);
    if(r == 1)
        retuneRx2();
    SetTxFilter();
    updateRxFocusUi();
}

// Load a receiver's live state into the controls (the routing must already point at it)
void MicronSDR::applyLive(const TuneMem &m)
{
    bool busy = memBusy;
    memBusy = true;
    int cur = pModeBut->checkedId();
    int md = loadMem(m, CurrentBandIndex, cur);
    qDebug() << "MicronSDR: applyLive -> mode" << md;
    if(md < 0 || md == DRM)
        md = AM;
    OnAgc(OptBands[CurrentBandIndex].RfGain);
    OnChangeMode(md);
    memBusy = busy;
}

// RX2 takes the settings of RX1 (switched on, band button, band edge crossed)
void MicronSDR::rx2TakeRx1Params()
{
    if(!rx2Running)
        return;
    if(rxFocus == 1)
    {
        rxLive[1] = rxLive[0];
        applyLive(rxLive[1]);
        retuneRx2();
    }
    else
    {
        int f1 = pGraph->pGl->GetDDSFreq() + pGraph->pGl->GetFilter();
        captureMem(rxLive[0], f1);
        rxLive[1] = rxLive[0];
        // apply to RX2 through the controls, then back to RX1
        rxFocus = 1;
        pGraph->pGl->setRxFocus(1);
        applyLive(rxLive[1]);
        retuneRx2();
        rxFocus = 0;
        pGraph->pGl->setRxFocus(0);
        applyLive(rxLive[0]);
    }
}

// Band key of the RX2 frequency: amateur band button, else 100 + frequency group
int MicronSDR::rx2Key(int f)
{
    int b = hamBandOf(f);
    return (b >= 0) ? b : 100 + freqGroupOf(f);
}

// Device RX1 / second DSP to the VFO B frequency (with the RX2 CW tone)
void MicronSDR::retuneRx2()
{
    if(dsp2Opened)
        pDsp2->SetRx1Osc(-(double)(pVfoB->value() - pGraph->pGl->GetDDSFreq()) + pGraph->pGl->GetPitch2());
}

// The active receiver: VFO A / VFO B indicator highlighted
void MicronSDR::updateRxFocusUi()
{
    bool two = rx2Running;
    ui->wdgVfoB->setStyleSheet((two && rxFocus == 1) ? "#wdgVfoB { border: 1px solid rgb(120, 200, 255); }" : "");
}

// Transmitter DSP (WDSP TXA channel): opened at the start (its FFTW plans), fed with silence
// while receiving, so the transmission starts with quiet buffers
bool MicronSDR::ensureDspTx()
{
    if(!pDspTx)
        return false;
    if(dspTxOpened)
        return true;
    qDebug() << "TX: opening the transmitter DSP (WDSP TXA)";
    pDspTx->Open();
    dspTxOpened = true;
    configureDspTx();
    qDebug() << "TX: transmitter DSP configured";
    return true;
}

void MicronSDR::configureDspTx()
{
    // the buffer sizes first, then the audio reset (it sets up the internal rings for these
    // sizes; done before them, a smaller DSP buffer left the output short - the monitored
    // and transmitted sound broke up periodically)
    pDspTx->SetSampleRate(pOpt->getSampleRate());
    pDspTx->SetAudioSize(pOpt->ui.cbPaBufferSize->currentText().toInt());
    pDspTx->AudioReset();
    pDspTx->SetTrx(TX);
    pDspTx->SetTxOsc(0.0);
    applyLeveler();
    pDspTx->SetMode((SDRMODE)txModeNow());
    SetTxFilter();
    OnComp(ui->pbComp->isChecked());
    OnComp(ui->slComp->value());
    OnCpdr(ui->pbCpdr->isChecked());
    OnCpdr(ui->slCpdr->value());
    OnGate(ui->pbGate->isChecked());
    OnGate(ui->slGate->value());
    OnEqTxChanged(0);
    OnDspEq(true);
    OnChangeTxPhaseRej(0);
    OnChangeTxGainRej(0);
    OnAmCarrier(pOpt->ui.sbTxCarrier->value());
}

// Second DSP: opened on the first use, so that a problem in it can't stop the program start
bool MicronSDR::ensureDsp2()
{
    if(!pDsp2)
        return false;
    if(dsp2Opened)
        return true;
    qDebug() << "RX2: opening the second receiver DSP";
    pDsp2->Open();
    qDebug() << "RX2: second receiver DSP opened";
    dsp2Opened = true;
    configureDsp2();
    qDebug() << "RX2: second receiver DSP configured";
    return true;
}

void MicronSDR::configureDsp2()
{
    pDsp2->SetSampleRate(pOpt->getSampleRate());
    pDsp2->SetPanaramaOn(true);     // as for RX1 (the levels depend on it)
    pDsp2->SetDcBlock(true);
    pDsp2->SetRx1On(true);
    pDsp2->SetRx1Volume(ui->slRx2Vol->value());
    pDsp2->setPanActive(true);      // the second receiver is heard only with the first one
    pDsp2->SetRx1Balance(ui->slRx2Bal->value());
    pDsp2->setQuiskAgcLookAhead(pOpt->sbAgcLookMs->value());
    pDsp2->SetAudioSize(pOpt->ui.cbPaBufferSize->currentText().toInt());
    pDsp2->AudioReset();                // after the sizes (see configureDspTx)
    // global DSP options (Options): the same for both receivers
    OnOptChangeAgcVals(0);
    OnOptChangeNrVals(0);
    OnOptChangeAnfVals(0);
    OnOptChangeNbsVals(0);
    OnEqRxChanged(0);
    OnDspEq(true);
}

// Audio callback: add the second receiver to the RX1 audio
void MicronSDR::mixRx2(float *outL, float *outR, unsigned long n)
{
    static float bufI[8192], bufQ[8192], outL2[8192], outR2[8192];
    if(!rx2Running || !pDsp2 || n > 8192)
        return;
    pSdrCtrl->readRx2Iq(bufI, bufQ, (int)n);
#if OWN_LEVEL_CALC
    rxSpecStore(1, bufI, bufQ, n);              // S-meter of the second receiver
#endif
    pDsp2->AudioCallback(bufI, bufQ, outL2, outR2, n);
    for(unsigned long i = 0; i < n; i++)
    {
        outL[i] += outL2[i];
        outR[i] += outR2[i];
    }
}

void MicronSDR::OnFilter2Hide(bool stat)
{
    ui->pbRx2->setChecked(stat);
    OnRx2(stat);
}

void MicronSDR::OnChangeFilter2Freq(int Freq)
{
    if(dsp2Opened)
        pDsp2->SetRx1Osc(-Freq + pGraph->pGl->GetPitch2());    // tunes device RX1
    disconnect(pVfoB, SIGNAL(valueChanged(int)), this, SLOT(OnVfoBChanged(int)));
    pVfoB->setValue(Freq + pGraph->pGl->GetDDSFreq());
    connect(pVfoB, SIGNAL(valueChanged(int)), this, SLOT(OnVfoBChanged(int)));
    if(rx2Running)
        saveRx2Mem();
}

void MicronSDR::OnVfoBChanged(int Freq)
{
    if(txFreqLocked())
    {
        // no frequency change during the transmission: VFO B back
        disconnect(pVfoB, SIGNAL(valueChanged(int)), this, SLOT(OnVfoBChanged(int)));
        pVfoB->setValue(pGraph->pGl->filter2Hz() + pGraph->pGl->GetDDSFreq());
        connect(pVfoB, SIGNAL(valueChanged(int)), this, SLOT(OnVfoBChanged(int)));
        return;
    }
    pGraph->pGl->SetFilter2(-pGraph->pGl->GetDDSFreq() + Freq);
    if(rx2Running)
        saveRx2Mem();
}

// VFO B at the start: the RX2 memory of the current amateur band, else of the last amateur
// band RX2 was used in, else the RX1 frequency
void MicronSDR::initVfoB()
{
    int f1 = pGraph->pGl->GetDDSFreq() + pGraph->pGl->GetFilter();
    int b = hamBandOf(f1);
    if(b < 0)
        b = rx2LastBand;
    int f2 = f1;
    if(b >= 0 && b < BAND_COUNT)
    {
        int lo, hi;
        hamBandRange(b, lo, hi);
        if(rx2Mem[b] >= lo && rx2Mem[b] <= hi)
            f2 = rx2Mem[b];
        else if(hamBandOf(f1) != b && hi > 0)
            f2 = ((lo + hi)/2 + 500)/1000*1000;
    }
    disconnect(pVfoB, SIGNAL(valueChanged(int)), this, SLOT(OnVfoBChanged(int)));
    pVfoB->setValue(f2);
    connect(pVfoB, SIGNAL(valueChanged(int)), this, SLOT(OnVfoBChanged(int)));
}

// RX2 frequency memory per amateur band button (the band VFO B is in)
void MicronSDR::saveRx2Mem()
{
    int f2 = pVfoB->value();
    int b = hamBandOf(f2);
    if(b >= 0)
    {
        rx2Mem[b] = f2;
        rx2LastBand = b;
    }
    rx2BandKey = rx2Key(f2);    // crossing a band edge: RX2 keeps its own settings
}

void MicronSDR::OnSwitchVfo(int VfoNum)
{
    if(txFreqLocked())
    {
        // the TX VFO is not switched during the transmission: the buttons back
        int cur = ui->pbSplit->isChecked() ? 1 : 0;
        if(pTxSplitPb->button(cur))
            pTxSplitPb->button(cur)->setChecked(true);
        return;
    }
    pGraph->pGl->SetTxVfo(VfoNum);
    SetTxFilter();
    pGraph->pGl->SetFilter2(-pGraph->pGl->GetDDSFreq() + pVfoB->value());
    if(VfoNum > 0)
        ui->pbSplit->setChecked(true);
    else ui->pbSplit->setChecked(false);
}

void MicronSDR::OnBal1()
{
    ui->slRx1Bal->setValue(50);
}

void MicronSDR::OnBal2()
{
    ui->slRx2Bal->setValue(50);
}

void MicronSDR::freqDbm()
{
    int f;
    float d;
    pGraph->pGl->GetPeak(&f, &d);
    emit emitFreqDbm(f, d);
}

void MicronSDR::setCalibrFreqCoeff(float val)
{
    pOpt->ui.sbColibrFreqNum->setValue(coeffToRef(val));
    pSdrCtrl->SetDdsCalibrate(val);
}

void MicronSDR::getSmeter()
{
    float val = dspRx()->CalculateMeters(SIGNAL_STRENGTH);
    emit emitDbm(val);
}

void MicronSDR::setCalibrDbmCoeff(int num, float val)
{
    CalibrateLevel[num] = val;
}

void MicronSDR::setLockIsRec(bool state)
{
    OnLock(state);
    pGraph->pGl->SetLockFilter(false);
    ui->pbLock->setEnabled(!state);
}

void MicronSDR::setLockIsPlay(bool state)
{
    OnLock(state);
    ui->pbMox->setDisabled(state);
    ui->pbTone->setDisabled(state);
    ui->pbLock->setDisabled(state);
    pSM->SetLockFreq(state);
    if(state)
    {
        saveDdsFreq = pGraph->pGl->GetDDSFreq();
        saveSampleRate = pOpt->getSampleRate();
        MainFreqChange(pMem->getCentralFreq() + pGraph->pGl->GetFilter());
        SetFreq(pMem->getCentralFreq() + pGraph->pGl->GetFilter());
        pGraph->pGl->SetDDSFreq(pMem->getCentralFreq());
        OnChangeMainFreq(pMem->getCentralFreq());
        if(pMem->sampleRateIndex() < 0)
        {
            qWarning() << "MicronSDR: setLockIsPlay(): Incorrect sample rate!";
            OnStart(false);
            setLock(LOCK_DIDABLE);
            connect(pMem, SIGNAL(FreqMem(int, int)), this, SLOT(OnChangeMainFreqWithWdgMem(int, int)));
            return;
        }
        int cb_idx = pMem->sampleRateIndex();
        pOpt->ui.cbPaSampleRate->setCurrentIndex(cb_idx);
        disconnect(pMem, SIGNAL(FreqMem(int, int)), this, SLOT(OnChangeMainFreqWithWdgMem(int, int)));
        if(UpdatesTimerID == 0)
            OnStart(true);
        if(ui->pbStart->isChecked())
            setLock(LOCK_DDS | LOCK_BAND | LOCK_MOX | LOCK_TONE | LOCK_LOCK);
    }
    else
    {
        setLock(LOCK_DIDABLE);
        MainFreqChange(saveDdsFreq + pGraph->pGl->GetFilter());
        SetFreq(saveDdsFreq + pGraph->pGl->GetFilter());
        pGraph->pGl->SetDDSFreq(saveDdsFreq);
        OnChangeMainFreq(saveDdsFreq);
        pOpt->setSampleRate((uint)saveSampleRate);
        pGraph->pGl->SetLockGrid(false);
        connect(pMem, SIGNAL(FreqMem(int, int)), this, SLOT(OnChangeMainFreqWithWdgMem(int, int)));
    }
    SetLockMode(true);
    pGraph->pGl->SetLockFilter(false);
    pGraph->pGl->SetLockBandFilter(false);
}

void MicronSDR::setIsPause(bool state)
{
    if(state)
        pGraph->pGl->Stop();
    else
        pGraph->pGl->Start();
}

void MicronSDR::changedPlayFile(bool state)
{
    if(pMem->sampleRateIndex() < 0)
    {
        qWarning() << "MicronSDR: changedPlayFile(): Incorrect sample rate!";
        OnStart(false);
        return;
    }
    pOpt->ui.cbPaSampleRate->setCurrentIndex(pMem->sampleRateIndex());
    if(UpdatesTimerID != 0)
    {
        pGraph->pGl->SetDDSFreq(pMem->getCentralFreq());
        OnChangeMainFreq(pMem->getCentralFreq());
    }
    if(ui->pbStart->isChecked())
    {
        ui->pbMox->setDisabled(state);
        ui->pbTone->setDisabled(state);
        ui->pbLock->setDisabled(state);
    }
}

void MicronSDR::setSunSDRState(QString ms)
{
    setWindowTitle(QString("MicronSDR " MICRON_BUILD "         ") + ms);
    // the same next to Start and the remote button (full screen: no title bar), one line,
    // cut at the right; all of it in the tool tip
    QString t = "  MicronSDR " MICRON_BUILD;
    if(!ms.trimmed().isEmpty())
        t += "   " + ms.simplified();
    ui->label_5->setTextFormat(Qt::PlainText);
    ui->label_5->setToolTip(t.trimmed());
    ui->label_5->setText(ui->label_5->fontMetrics().elidedText(t, Qt::ElideRight, 700) + "   ");
}

void MicronSDR::setWavePath(QString path)
{
    pMem->pIqList->setWaveDir(path);
}

void MicronSDR::onPlayVoice(bool state)
{
    if(!pVoiceRec->onPlay(state))
    {
        if(state)
        {
            state = false;
            ui->pbVoicePlay->setChecked(false);
            connect(pSM, SIGNAL(FreqChange(int)), this, SLOT(OnChangeStationFreq(int)));
        }
    }
    ui->pbVoicePlay->setChecked(state);
    ui->pbVoiceRec->setEnabled(!ui->pbVoicePlay->isChecked());
}

void MicronSDR::onRecVoice(bool state)
{
    if(!pVoiceRec->onRec(state))
    {
        if(state)
        {
            state = false;
            ui->pbVoiceRec->setChecked(false);
        }
    }
    ui->pbVoiceRec->setChecked(state);
    ui->pbVoicePlay->setEnabled(!ui->pbVoiceRec->isChecked());
}

void MicronSDR::resetRitValue()
{
    ui->sbRit->setValue(0);
}

void MicronSDR::OnChangeBandFilter(int value)
{
    disconnect(pGraph->pGl, SIGNAL(ChangeFilterLowFreq(int)), this, SLOT(OnChangeLowFilterFreq(int)));
    disconnect(pGraph->pGl, SIGNAL(ChangeFilterHighFreq(int)), this, SLOT(OnChangeHighFilterFreq(int)));
    pGraph->pGl->SetBandFilter(ui->sbVarLowFreq->value(), ui->sbVarHighFreq->value());
    connect(pGraph->pGl, SIGNAL(ChangeFilterLowFreq(int)), this, SLOT(OnChangeLowFilterFreq(int)));
    connect(pGraph->pGl, SIGNAL(ChangeFilterHighFreq(int)), this, SLOT(OnChangeHighFilterFreq(int)));
}

void MicronSDR::setUpdateTime(int ms)
{
    if(UpdatesTimerID)
        killTimer(UpdatesTimerID);
    UpdatesTimerID = startTimer(ms);
}

void MicronSDR::calcVectorRamp(int samplerate, int silenceTime, int rampTime)
{
    int size1 = qFloor((float)silenceTime/(1.0f/(samplerate/1000.0f)));
    int size2 = qFloor((float)rampTime/(1.0f/(samplerate/1000.0f)));
    vecRamp.clear();
    vecRamp.resize(size1 + size2);
    memset(vecRamp.data(), 0.0f, sizeof(float)*(size1 + size2));
    for(int i = 0; i < size2; i++)
        vecRamp.data()[i+size1] = 1.0 - qExp((float)i / (size2/(-5.0)));
}

void MicronSDR::setRxEnable(bool state)
{
    pDsp->SetRitEnable(state);
    pDsp->SetRx1Osc((float)(-pGraph->pGl->GetFilter()));
}

void MicronSDR::OnNewTune(long freq)
{
    int filter_freq = freq - pGraph->pGl->GetDDSFreq();
    pGraph->pGl->SetFilter(filter_freq);
    SetFreq(freq);
    MainFreqChange(freq);
}

void MicronSDR::OnNewDDS(long freq)
{
    pGraph->pGl->SetDDSFreq(freq);
    int tune = freq + pGraph->pGl->GetFilter();
    SetFreq(tune);
    MainFreqChange(tune);
}

void MicronSDR::setLock(int flags)
{
    flagLock = flags;
    if(flags & LOCK_DDS)
    {
        ui->pbDg9->setEnabled(false);
        ui->pbDg8->setEnabled(false);
        ui->pbDg7->setEnabled(false);
        ui->pbDg6->setEnabled(false);
        ui->pbDg5->setEnabled(false);
        ui->pbDg4->setEnabled(false);
        ui->pbDg3->setEnabled(false);
        ui->pbDg2->setEnabled(false);
        ui->pbDg1->setEnabled(false);
        ui->pbDg0->setEnabled(false);
        pSM->setLockBand(true);
        pSM->SetLockFreq(true);
        pGraph->pGl->SetLockGrid(true);
        ui->pbFdown->setEnabled(false);
        ui->pbFlist->setEnabled(false);
        ui->pbFup->setEnabled(false);
#ifdef Q_OS_WIN
        disconnect(pPanel, SIGNAL(mainFreq(int)), this, SLOT(ChangeValcoder(int)));
        disconnect(pPanel, SIGNAL(memory(int)), this, SLOT(OnPanChangeMemory(int)));
#endif
    }
    else
    {
        ui->pbDg9->setEnabled(true);
        ui->pbDg8->setEnabled(true);
        ui->pbDg7->setEnabled(true);
        ui->pbDg6->setEnabled(true);
        ui->pbDg5->setEnabled(true);
        ui->pbDg4->setEnabled(true);
        ui->pbDg3->setEnabled(true);
        ui->pbDg2->setEnabled(true);
        ui->pbDg1->setEnabled(true);
        ui->pbDg0->setEnabled(true);
        pSM->setLockBand(false);
        pSM->SetLockFreq(false);
        pGraph->pGl->SetLockGrid(false);
        ui->pbFdown->setEnabled(true);
        ui->pbFlist->setEnabled(true);
        ui->pbFup->setEnabled(true);
#ifdef Q_OS_WIN
        connect(pPanel, SIGNAL(mainFreq(int)), this, SLOT(ChangeValcoder(int)));
        connect(pPanel, SIGNAL(memory(int)), this, SLOT(OnPanChangeMemory(int)));
#endif
    }
    if(flags & LOCK_FILTER)
    {
        pGraph->pGl->SetLockFilter(true);
#ifdef Q_OS_WIN
        disconnect(pPanel, SIGNAL(filter(int)), this, SLOT(OnPanChangeFilter(int)));
        disconnect(pPanel, SIGNAL(ifVal(int)), this, SLOT(OnPanIF(int)));
#endif
    }
    else
    {
        pGraph->pGl->SetLockFilter(false);
#ifdef Q_OS_WIN
        connect(pPanel, SIGNAL(filter(int)), this, SLOT(OnPanChangeFilter(int)));
        connect(pPanel, SIGNAL(ifVal(int)), this, SLOT(OnPanIF(int)));
#endif
    }
    if(flags & LOCK_FILTER_BAND)
    {
        pGraph->pGl->SetLockBandFilter(true);
        ui->sbVarHighFreq->setEnabled(false);
        ui->sbVarLowFreq->setEnabled(false);
        ui->pbF0->setEnabled(false);
        ui->pbF1->setEnabled(false);
        ui->pbF2->setEnabled(false);
        ui->pbF3->setEnabled(false);
        ui->pbF4->setEnabled(false);
        ui->pbF5->setEnabled(false);
        ui->pbF6->setEnabled(false);
        ui->pbF7->setEnabled(false);
        ui->pbF8->setEnabled(false);
#ifdef Q_OS_WIN
        disconnect(pPanel, SIGNAL(filterHigh(int)), this, SLOT(OnPanFilterHigh(int)));
        disconnect(pPanel, SIGNAL(filterLow(int)), this, SLOT(OnPanFilterLow(int)));
        disconnect(pPanel, SIGNAL(filterWidth(int)), this, SLOT(OnPanFilterWidth(int)));
        disconnect(pPanel, SIGNAL(filterShift(int)), this, SLOT(OnPanFilterShift(int)));
#endif
    }
    else
    {
        pGraph->pGl->SetLockBandFilter(false);
        ui->sbVarHighFreq->setEnabled(true);
        ui->sbVarLowFreq->setEnabled(true);
        ui->pbF0->setEnabled(true);
        ui->pbF1->setEnabled(true);
        ui->pbF2->setEnabled(true);
        ui->pbF3->setEnabled(true);
        ui->pbF4->setEnabled(true);
        ui->pbF5->setEnabled(true);
        ui->pbF6->setEnabled(true);
        ui->pbF7->setEnabled(true);
        ui->pbF8->setEnabled(true);
#ifdef Q_OS_WIN
        connect(pPanel, SIGNAL(filterHigh(int)), this, SLOT(OnPanFilterHigh(int)));
        connect(pPanel, SIGNAL(filterLow(int)), this, SLOT(OnPanFilterLow(int)));
        connect(pPanel, SIGNAL(filterWidth(int)), this, SLOT(OnPanFilterWidth(int)));
        connect(pPanel, SIGNAL(filterShift(int)), this, SLOT(OnPanFilterShift(int)));
#endif
    }
    if(flags & LOCK_BAND)
    {
        ui->widget_6->setEnabled(false);
        pSM->setLockBand(true);
        pSM->SetLockFreq(true);
#ifdef Q_OS_WIN
        disconnect(pPanel, SIGNAL(band(int)), this, SLOT(OnPanChangeBand(int)));
        disconnect(pPanel, SIGNAL(memory(int)), this, SLOT(OnPanChangeMemory(int)));
#endif
    }
    else
    {
        ui->widget_6->setEnabled(true);
        pSM->setLockBand(false);
        pSM->SetLockFreq(false);
#ifdef Q_OS_WIN
        connect(pPanel, SIGNAL(band(int)), this, SLOT(OnPanChangeBand(int)));
        connect(pPanel, SIGNAL(memory(int)), this, SLOT(OnPanChangeMemory(int)));
#endif
    }
    if(flags & LOCK_MODE)
    {
        ui->widget_5->setEnabled(false);
        pSM->setLockMode(true);
#ifdef Q_OS_WIN
        disconnect(pPanel, SIGNAL(mode(int)), this, SLOT(OnPanChangeMode(int)));
#endif
    }
    else
    {
        ui->widget_5->setEnabled(true);
        pSM->setLockMode(false);
#ifdef Q_OS_WIN
        connect(pPanel, SIGNAL(mode(int)), this, SLOT(OnPanChangeMode(int)));
#endif
    }
    if(flags & LOCK_MOX)
        ui->pbMox->setEnabled(false);
    else if(ui->pbStart->isChecked())
        ui->pbMox->setEnabled(true);
    if(flags & LOCK_TONE)
        ui->pbTone->setEnabled(false);
    else if(ui->pbStart->isChecked())
        ui->pbTone->setEnabled(true);
    if(flags & LOCK_LOCK)
        ui->pbLock->setEnabled(false);
    else
        ui->pbLock->setEnabled(true);
    if((flags & LOCK_RIT) || rx2Running)      // no RIT with the second receiver
    {
        ui->pbRitOn->setEnabled(false);
        ui->pbRitReset->setEnabled(false);
        ui->sbRit->setEnabled(false);
    }
    else
    {
        ui->pbRitOn->setEnabled(true);
        ui->pbRitReset->setEnabled(true);
        ui->sbRit->setEnabled(true);
    }
    if(flags & LOCK_SPLIT)
    {
        ui->pbSplit->setEnabled(false);
        ui->pbAtoB->setEnabled(false);
        ui->pbAfromB->setEnabled(false);
        ui->pbAswapB->setEnabled(false);
        ui->wdgVfoB->setEnabled(false);
        ui->pbVfoB_Up_Band->setEnabled(false);
        ui->pbVfoB_Down_Band->setEnabled(false);
    }
    else
    {
        ui->pbSplit->setEnabled(true);
        ui->pbAtoB->setEnabled(true);
        ui->pbAfromB->setEnabled(true);
        ui->pbAswapB->setEnabled(true);
        ui->wdgVfoB->setEnabled(true);
        ui->pbVfoB_Up_Band->setEnabled(true);
        ui->pbVfoB_Down_Band->setEnabled(true);
    }
    if(flags & LOCK_PREAMP)
    {
        ui->pbPreamp->setEnabled(false);
#ifdef Q_OS_WIN
       disconnect(pPanel, SIGNAL(preamp(int)), this, SLOT(OnPanChangePreamp(int)));
#endif
    }
    else
    {
        ui->pbPreamp->setEnabled(true);
#ifdef Q_OS_WIN
        connect(pPanel, SIGNAL(preamp(int)), this, SLOT(OnPanChangePreamp(int)));
#endif
    }
    if(flags & LOCK_VOICE)
    {
        ui->pbVoicePlay->setEnabled(false);
        ui->pbVoiceRec->setEnabled(false);
    }
    else  if(ui->pbStart->isChecked())
    {
        ui->pbVoicePlay->setEnabled(true);
        ui->pbVoiceRec->setEnabled(true);
    }
}

// VFO B band arrows: the second receiver to the next / previous amateur band (160 m at the
// bottom .. 10 m at the top, no wrap-around), to its remembered RX2 frequency there (else the
// middle of the band). The current VFO B frequency is remembered for its band first.
void MicronSDR::changedVfoBUp()
{
    stepVfoBBand(+1);
}

void MicronSDR::changedVfoBDown()
{
    stepVfoBBand(-1);
}

void MicronSDR::stepVfoBBand(int dir)
{
    if(txFreqLocked())
        return;                         // no frequency change during the transmission
    int f = pVfoB->value();
    int b = hamBandOf(f);
    int target = -1;
    if(b >= BAND160M && b <= BAND10M)
        target = b + dir;
    else
    {
        // outside the amateur bands: the nearest band in that direction
        for(int k = BAND160M; k <= BAND10M; k++)
        {
            int lo, hi;
            hamBandRange(k, lo, hi);
            if(hi <= 0)
                continue;
            if(dir > 0 && lo > f)
                { target = k; break; }
            if(dir < 0 && hi < f)
                target = k;
        }
    }
    if(target < BAND160M || target > BAND10M)
        return;                         // 160 m / 10 m reached: no wrap-around
    int lo, hi;
    hamBandRange(target, lo, hi);
    if(hi <= 0)
        return;
    if(b >= BAND160M && b <= BAND10M)
        saveRx2Mem();                   // the band left keeps its VFO B frequency
    int f2 = rx2Mem[target];
    if(f2 < lo || f2 > hi)
        f2 = ((lo + hi)/2 + 500)/1000*1000;
    // HF range of VFO B (the old 2 m / 70 cm steps of these arrows are gone)
    numBandVfoB = 0;
    pVfoB->setMinValue(0);
    pVfoB->setMaxValue(65000000);
    pVfoB->setValue(f2);                // OnVfoBChanged: the second receiver retunes
    rx2LastBand = target;
}

//key assign for panel or shortcut with keyboard
// the keyboard hotkeys (bands, modes, volume, ...) are off: they fired while typing into
// the fields (callsign, locator) and changed the band; true brings them back
static const bool HOTKEYS_ON = false;

void MicronSDR::keyPressEvent(QKeyEvent *event)
{
    if(!HOTKEYS_ON)
    {
        QWidget::keyPressEvent(event);
        return;
    }
    switch (event->key()) {

    case Qt::Key_0:// Change to band 160m
        OnChangeBand(0);
        break;
    case Qt::Key_1:// Change to band 80m
        OnChangeBand(1);
        break;
    case Qt::Key_2:// Change to band 60m
        OnChangeBand(2);
        break;
    case Qt::Key_3:// Change to band 40m
        OnChangeBand(3);
        break;
    case Qt::Key_4:// Change to band 30m
        OnChangeBand(4);// 30m
        break;
    case Qt::Key_5:// Change to band 20m
        OnChangeBand(5);
        break;
    case Qt::Key_6:// Change to band 17m
        OnChangeBand(6);
        break;
    case Qt::Key_7:// Change to band 15m
        OnChangeBand(7);
        break;
    case Qt::Key_8:// Change to band 12m
        OnChangeBand(8);
        break;
    case Qt::Key_9:// Change to band 10m
        OnChangeBand(9);
        break;
    case Qt::Key_Asterisk:// Change to band 6m
        OnChangeBand(10);
        break;
    case Qt::Key_Q:// Change to mode AM
        OnChangeMode(6);
        break;
    case Qt::Key_W:// Change to mode SAM
        OnChangeMode(10);
        break;
    case Qt::Key_E:// was DSB (removed)
        break;
    case Qt::Key_R:// Change to mode LSB
        OnChangeMode(0);
        break;
    case Qt::Key_T:// Change to mode USB
        OnChangeMode(1);
        break;
    case Qt::Key_Y:// Change to mode CWL
        OnChangeMode(3);
        break;
    case Qt::Key_U:// Change to mode CWU
        OnChangeMode(4);
        break;
    case Qt::Key_I:// Change to mode NFM
        OnChangeMode(5);
        break;
    case Qt::Key_O:// Change to mode FDV (FreeDV)
        OnChangeMode(8);
        break;
    case Qt::Key_P:// Change to mode DIGL
        OnChangeMode(9);
        break;
    case Qt::Key_BracketLeft:// Change to mode DIGU
        OnChangeMode(7);
        break;
    case Qt::Key_BracketRight:// Change to mode FDV (DRM removed)
        OnChangeMode(FDV);
        break;
    case Qt::Key_A://volume up
    {
        int Vol = ui->slVol->value();
        if (Vol<=100)
            Vol++;
        else
            Vol=100;
        ui->slVol->setValue(Vol);
    }
        break;
    case Qt::Key_S://volume down
    {
        int Vol = ui->slVol->value();
        if (Vol>0)
            Vol--;
        else
            Vol=0;
        ui->slVol->setValue(Vol);
     }
        break;
    case Qt::Key_D://Agc up
    {
        ui->slAgc->setValue(qMin(0, ui->slAgc->value() + 1));
    }
        break;
    case Qt::Key_F://Agc down
    {
        ui->slAgc->setValue(qMax((int)RF_ATT_MIN, ui->slAgc->value() - 1));
    }
        break;
    case Qt::Key_G://Drive up
    {
        int Drive = ui->slDrive->value();
        if (Drive<=10000)
            Drive +=50;
        else
            Drive = 10000;
        ui->slDrive->setValue(Drive);
    }
        break;
    case Qt::Key_H://Drive down
    {
        int Drive = ui->slDrive->value();
        if (Drive>0)
            Drive -=50;
        else
            Drive = 0;
        ui->slDrive->setValue(Drive);
    }
        break;
    case Qt::Key_J://Mic up
    {
        int Mic = ui->slMic->value();
        if (Mic<=70)
            Mic++;
        else
            Mic = 70;
        ui->slMic->setValue(Mic);
    }
        break;
    case Qt::Key_K://Mic down
    {
        int Mic = ui->slMic->value();
        if (Mic>0)
            Mic--;
        else
            Mic = 0;
        ui->slMic->setValue(Mic);
    }
        break;
    case Qt::Key_L://Sql up
    {
        int Sql = ui->slSql->value();
        if (Sql<=0)
            Sql++;
        else
            Sql = 0;
        ui->slSql->setValue(Sql);
    }
        break;
    case Qt::Key_Semicolon://Sql down
    {
        int Sql = ui->slSql->value();
        if (Sql>-160)
            Sql--;
        else
            Sql = -160;
        ui->slSql->setValue(Sql);
    }
        break;
    case Qt::Key_Apostrophe://Sql On/Off
        OnPanChangeSqlState();
        break;
    case Qt::Key_Z://BIN On/Off
        OnPanChangeBin();
        break;
    case Qt::Key_X://NR On/Off
        OnPanChangeNr();
        break;
    case Qt::Key_C://NB On/Off
        OnPanChangeNb();
        break;
    case Qt::Key_V://NB2 On/Off
        OnPanChangeNb2();
        break;
    case Qt::Key_B://ANF On/Off
        OnPanChangeAnf();
        break;
    default:
        qDebug()<<"I press "<<event->text();
        break;
    }

}


//key assign for panel or shortcut with keyboard
void MicronSDR::keyReleaseEvent(QKeyEvent *event)
{
    if(!HOTKEYS_ON)
    {
        QWidget::keyReleaseEvent(event);
        return;
    }
    switch (event->key()) {

    case Qt::Key_N://Band up
    {
        int Tmp = pBandBut->checkedId();
        if(--Tmp < 0)
            Tmp = 13;
        OnChangeBand(Tmp);
    }
        break;
    case Qt::Key_M://Band down
    {
        int Tmp = pBandBut->checkedId();
        if(++Tmp > 13)
            Tmp = 0;
        OnChangeBand(Tmp);
    }
        break;
    case Qt::Key_Comma://Mode left
    {
        int Tmp = pModeBut->checkedId();
        qDebug()<<"Mode before"<<Tmp;
        if(--Tmp < 0)
            Tmp = 11;
        OnChangeMode(Tmp);

    }
        break;
    case Qt::Key_Period://Mode right
    {
        int Tmp = pModeBut->checkedId();
        if(++Tmp > 11)
            Tmp = 0;
        OnChangeMode(Tmp);
    }
        break;
    case Qt::Key_Up://Step freq up
    {
        int Index =  pMenuStep->actions().indexOf(pAgStep->checkedAction());
        if(++Index > 18)
            Index = 0;
        OnStepChanged(Index);
    }
        break;
    case Qt::Key_Down://Step freq down
    {
        int Index =  pMenuStep->actions().indexOf(pAgStep->checkedAction());
        if(--Index < 0)
            Index = 18;
        OnStepChanged(Index);
    }
        break;
    case Qt::Key_Right://Change freq up with step
    {
        int Tmp = 0;
        if(++Tmp > 1)
            Tmp = 1;
        ChangeValcoder(Tmp);
    }
        break;
    case Qt::Key_Left://Change freq down with step
    {
        int Tmp = 0;
        if(--Tmp < -1)
            Tmp = -1;
        ChangeValcoder(Tmp);
    }
        break;
    case Qt::Key_PageUp://Change up filter freq with step
    {
        if(txFreqLocked())
            break;
        int Index =  pMenuStep->actions().indexOf(pAgStep->checkedAction());
        int Tmp = pGraph->pGl->GetFilter();
        if(++Tmp > pOpt->ui.cbPaSampleRate->currentText().toInt()/2.0)
            Tmp = -pOpt->ui.cbPaSampleRate->currentText().toInt()/2.0;
        qDebug()<<"+Tmp = "<<Tmp;
        pGraph->pGl->SetFilter(Tmp+StepDDSHz[Index]-1);
    }
        break;
    case Qt::Key_PageDown://Change down filter freq with step
    {
        if(txFreqLocked())
            break;
        int Index =  pMenuStep->actions().indexOf(pAgStep->checkedAction());
        int Tmp = pGraph->pGl->GetFilter();
        if(--Tmp < -pOpt->ui.cbPaSampleRate->currentText().toInt()/2.0)
            Tmp = pOpt->ui.cbPaSampleRate->currentText().toInt()/2.0;
             qDebug()<<"-Tmp = "<<Tmp;
        pGraph->pGl->SetFilter(Tmp-StepDDSHz[Index]+1);
    }
        break;
    default:
        qDebug()<<"I release "<<event->text();
        break;
    }
}

// the PS button: its colour and tooltip from the state of PsUnit
void MicronSDR::updatePsButton()
{
    if(!pPs || !pbPS)
        return;
    const PsUnit::Status s = pPs->status();
    QString col, what;
    switch(s.state)
    {
    case PsUnit::ST_OFF:        what = "off"; break;
    case PsUnit::ST_NOLIB:      col = "#ff6060"; what = "not available: libwdsp.dll without PureSignal"; break;
    case PsUnit::ST_CW:         col = "#909090"; what = "CW: not possible (the carrier is not from TX0)"; break;
    case PsUnit::ST_IDLE:
        col = s.correcting ? "#60d060" : "#e0c060";
        what = s.correcting ? "on - the correction is ready (used while transmitting)"
                            : "on - no correction yet: transmit 2 TONE or speech near full level";
        break;
    case PsUnit::ST_NOFEEDBACK: col = "#ff6060"; what = "transmitting - NO FEEDBACK at the TX frequency"; break;
    case PsUnit::ST_SEARCH:     col = "#e0c060"; what = "transmitting - finding the delay / IQ convention (2 TONE or speech)"; break;
    case PsUnit::ST_COLLECT:    col = "#e0c060"; what = "transmitting - collecting the feedback"; break;
    case PsUnit::ST_CORRECTING: col = "#60d060"; what = "transmitting - correcting"; break;
    }
    const QString style = col.isEmpty() ? QString() : QString("QPushButton { color: %1; }").arg(col);
    if(style != psStyle)
    {
        psStyle = style;
        pbPS->setStyleSheet(style);
    }
    QString tip = "PureSignal (predistortion of the PA): " + what +
        QString("\nDelay D = %1 TX samples (%2), feedback %3")
            .arg(pPs->delay(), 0, 'f', 2)
            .arg(pPs->delaySearched() ? QString("searched, residual %1 dB").arg(s.residualDb, 0, 'f', 1) : QString("not searched yet"))
            .arg(pPs->conj() < 0 ? QString("IQ not known yet") : pPs->conj() ? QString("conjugated") : QString("as sent")) +
        QString("\nAttenuator while transmitting: %1 dB%2").arg(s.att).arg(psAttAuto ? " (automatic)" : " (fixed)");
    if(TrxMode == TX && s.state >= PsUnit::ST_NOFEEDBACK)
        tip += QString("\nFeedback peak %1 dBFS, WDSP level %2, packets used %3 / skipped %4 / CLIP %5")
                   .arg(s.peakDb, 0, 'f', 1).arg(s.fbLevel).arg(s.used).arg(s.skipped).arg(s.clip);
    tip += "\nRight click: the attenuator, reset, delay search";
    if(pbPS->toolTip() != tip)
        pbPS->setToolTip(tip);
}

// the name of a Drive slot: the band by its lower edge, or "other" outside the amateur bands
QString MicronSDR::psBandName(int slot)
{
    if(slot < 0 || slot >= BAND_COUNT)
        return "other";
    int lo = 0, hi = 0;
    hamBandRange(slot, lo, hi);
    return QString("band_%1kHz").arg(lo / 1000);
}

// the TX frequency is in another band now: the correction of the old one dropped; the saved one
// of the new band loaded (if wanted and there is one)
void MicronSDR::psBandChanged(int slot)
{
    pPs->resetCorrection();
    if(psAutoLoad)
        pPs->restoreCorrection(PsWindow::corrFile(psBandName(slot)));
}

void MicronSDR::openPsWindow()
{
    if(!pPsWin)
    {
        PsWindow::Host h;
        h.psOn = [this]() { return pbPS->isChecked(); };
        h.setPsOn = [this](bool on) { pbPS->setChecked(on); };
        h.twoToneOn = [this]() { return twoToneOn; };
        h.setTwoTone = [this](bool on) { onTwoTone(on); };
        h.bandName = [this]() { return psBandName(driveSlotOf(txFreqNow())); };
        h.attAuto = [this]() { return psAttAuto; };
        h.attDb = [this]() { return pSdrCtrl->psAttDb(); };
        h.setAtt = [this](bool a, int db) {
            psAttAuto = a;
            pSdrCtrl->setPsAtt(a, db);
            updatePsButton();
        };
        h.autoLoad = [this]() { return psAutoLoad; };
        h.setAutoLoad = [this](bool on) { psAutoLoad = on; };
        h.transmitting = [this]() { return TrxMode == TX; };
        pPsWin = new PsWindow(pPs, h, 0);   // a top level window (deleted in the destructor)
        pPsWin->setWindowIcon(windowIcon());
    }
    pPsWin->show();
    pPsWin->raise();
    pPsWin->activateWindow();
}

// ---------- the main window without the system title bar ----------
// The system title bar showed nothing the top panel does not show. After AetherSDR (https://
// github.com/ten9876/AetherSDR, GPL-3: src/gui/WindowChrome.h, MainWindow.cpp
// applyWindowsCaptionStyles / applyWindowsFrameColor / nativeEvent): on Windows the window keeps
// its system frame with the client area expanded over the title bar (Qt::ExpandedClientAreaHint),
// so Windows still draws the shadow and (Windows 11) the rounded corners, resizes at the edges and
// snaps; elsewhere it is frameless. The top panel (its empty places and labels) moves the window
// (QWindow::startSystemMove), a double-click there maximizes / restores; Minimize, Maximize /
// Restore and Close at the top right, as on a system window.
static QIcon frameIcon(int kind)                        // 0 minimize, 1 maximize, 2 restore
{
    const qreal dpr = 3.0;                              // sharp on any display scale
    QPixmap pm(QSize(10, 10) * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    QPen pen(QColor(0xEB, 0xEB, 0xEB));
    pen.setWidthF(1.0);
    pen.setCapStyle(Qt::FlatCap);
    p.setPen(pen);
    if(kind == 0)
        p.drawLine(QPointF(0.5, 5.5), QPointF(9.5, 5.5));
    else if(kind == 1)
        p.drawRect(QRectF(0.5, 0.5, 9.0, 9.0));
    else
    {
        p.drawRect(QRectF(0.5, 2.5, 7.0, 7.0));
        p.drawPolyline(QPolygonF() << QPointF(2.5, 2.5) << QPointF(2.5, 0.5) << QPointF(9.5, 0.5)
                                   << QPointF(9.5, 7.5) << QPointF(7.5, 7.5));
    }
    p.end();
    return QIcon(pm);
}

void MicronSDR::setupFrameless()
{
    Qt::WindowFlags f = windowFlags();
#ifdef Q_OS_WIN
    // AetherSDR WindowChrome::chromeFlags (Windows, enabled): the expanded client area, the
    // caption buttons are ours - without the button hints Qt neither draws nor hit-tests its
    // own; WS_MINIMIZEBOX / WS_MAXIMIZEBOX are put back natively (applyWindowsCaption)
    f.setFlag(Qt::FramelessWindowHint, false);
    f.setFlag(Qt::ExpandedClientAreaHint, true);
    f.setFlag(Qt::NoTitleBarBackgroundHint, true);
    f.setFlag(Qt::CustomizeWindowHint, true);
    f.setFlag(Qt::WindowTitleHint, false);
    f.setFlag(Qt::WindowSystemMenuHint, true);
    f.setFlag(Qt::WindowMinimizeButtonHint, false);
    f.setFlag(Qt::WindowMaximizeButtonHint, false);
    f.setFlag(Qt::WindowCloseButtonHint, false);
#else
    f.setFlag(Qt::FramelessWindowHint, true);
#endif
    setAttribute(Qt::WA_ContentsMarginsRespectsSafeArea, false);
    setAttribute(Qt::WA_TranslucentBackground, false);
    setWindowFlags(f);
    ui->pbMinimize->setIcon(frameIcon(0));
    ui->pbMinimize->setIconSize(QSize(10, 10));
    ui->pbMaximize->setIconSize(QSize(10, 10));
    updateMaxButton();
    connect(ui->pbMinimize, &QPushButton::clicked, this, [this]() { showMinimized(); });
    connect(ui->pbMaximize, &QPushButton::clicked, this, [this]() {
        if(isFullScreen())
            return;
        if(isMaximized())
            showNormal();
        else
            showMaximized();
    });
    // the top panel and its passive children (labels, spacers) move the window
    ui->wdgTopPanel->installEventFilter(this);
    for(QWidget *w : ui->wdgTopPanel->findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly))
        if(!qobject_cast<QAbstractButton *>(w))
            w->installEventFilter(this);
}

void MicronSDR::updateMaxButton()
{
    // v342: the full screen button: the arrow up (to the full screen), the same arrow down in it
    // (back to the view it had)
    ui->pbShowFullScreen->setText(isFullScreen() ? QString(QChar(0x2199)) : QString(QChar(0x2197)));
    ui->pbShowFullScreen->setToolTip(isFullScreen() ? tr("Exit full screen") : tr("Full screen"));
    const bool max = isMaximized();
    ui->pbMaximize->setIcon(frameIcon(max ? 2 : 1));
    ui->pbMaximize->setToolTip(max ? tr("Restore") : tr("Maximize"));
    ui->pbMaximize->setEnabled(!isFullScreen());
}

void MicronSDR::changeEvent(QEvent *event)
{
    if(event->type() == QEvent::WindowStateChange)
    {
        updateMaxButton();
    }
    QWidget::changeEvent(event);
}

bool MicronSDR::eventFilter(QObject *obj, QEvent *event)
{
    // the top panel (its empty places, labels): move, double-click: maximize / restore
    const QEvent::Type t = event->type();
    QWidget *w = qobject_cast<QWidget *>(obj);
    const bool panel = w && (w == ui->wdgTopPanel || (w->parentWidget() == ui->wdgTopPanel
                                                      && !qobject_cast<QAbstractButton *>(w)));
    if(panel && (t == QEvent::MouseButtonPress || t == QEvent::MouseButtonDblClick) && !isFullScreen())
    {
        QMouseEvent *me = static_cast<QMouseEvent *>(event);
        if(me->button() == Qt::LeftButton && windowHandle())
        {
            if(t == QEvent::MouseButtonDblClick)
            {
                if(isMaximized())
                    showNormal();
                else
                    showMaximized();
            }
            else
                windowHandle()->startSystemMove();
            return true;
        }
    }
    return QWidget::eventFilter(obj, event);
}

#ifdef Q_OS_WIN
// user32 / dwmapi functions of Windows 10 / 11, looked up at run time (no import of newer APIs)
namespace {
typedef UINT (WINAPI *GetDpiForWindowFn)(HWND);
typedef int (WINAPI *GetSystemMetricsForDpiFn)(int, UINT);
typedef HRESULT (WINAPI *DwmSetWindowAttributeFn)(HWND, DWORD, LPCVOID, DWORD);
GetDpiForWindowFn pGetDpiForWindow()
{
    static GetDpiForWindowFn f = (GetDpiForWindowFn)(void *)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow");
    return f;
}
GetSystemMetricsForDpiFn pGetSystemMetricsForDpi()
{
    static GetSystemMetricsForDpiFn f = (GetSystemMetricsForDpiFn)(void *)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetSystemMetricsForDpi");
    return f;
}
DwmSetWindowAttributeFn pDwmSetWindowAttribute()
{
    static HMODULE m = LoadLibraryW(L"dwmapi.dll");
    static DwmSetWindowAttributeFn f = m ? (DwmSetWindowAttributeFn)(void *)GetProcAddress(m, "DwmSetWindowAttribute") : nullptr;
    return f;
}
// the resize band of the system frame at this window's DPI (SM_CXSIZEFRAME + SM_CXPADDEDBORDER)
void frameBorder(HWND h, int *bx, int *by)
{
    const UINT dpi = pGetDpiForWindow() ? pGetDpiForWindow()(h) : 96;
    if(pGetSystemMetricsForDpi())
    {
        const int padded = pGetSystemMetricsForDpi()(SM_CXPADDEDBORDER, dpi);
        *bx = pGetSystemMetricsForDpi()(SM_CXSIZEFRAME, dpi) + padded;
        *by = pGetSystemMetricsForDpi()(SM_CYSIZEFRAME, dpi) + padded;
    }
    else
    {
        const int padded = GetSystemMetrics(SM_CXPADDEDBORDER);
        *bx = GetSystemMetrics(SM_CXSIZEFRAME) + padded;
        *by = GetSystemMetrics(SM_CYSIZEFRAME) + padded;
    }
}
} // namespace

// v357: the panorama (with its scale, its buttons and the FT strip under it) popped out into a
// window of its own and back, as AetherSDR PanadapterStack::floatPanadapter / dockPanadapter: the
// panorama hidden while it moves (its QRhi made again in the other window), shown on the next
// turn of the event loop. remember: the state saved for the next start (not at the start itself,
// nor when the program ends).
void MicronSDR::panPopOut(bool out, bool remember)
{
    if(out == (panWindow != nullptr))
        return;
    QVBoxLayout *gl = qobject_cast<QVBoxLayout *>(graphBox->layout());
    if(!gl)
        return;
    QSettings st(QDir::homePath() + "/MicronSDR/Options.ini", QSettings::IniFormat);
    if(!panPlaceholder)
    {
        panPlaceholder = new QLabel(tr("The panadapter is in a separate window"), graphBox);
        panPlaceholder->setObjectName("panPlaceholder");
        panPlaceholder->setAlignment(Qt::AlignCenter);
        panPlaceholder->setStyleSheet(Theme::resolve("QLabel { color: {{color.text.secondary}}; }"));
        panPlaceholder->hide();
    }
    pGraph->hide();
    if(out)
    {
        const QRect was(pGraph->mapToGlobal(QPoint(0, 0)), pGraph->size());
        PanWindow *w = new PanWindow(this);
        w->setWindowTitle("MicronSDR - Panadapter");
        w->setWindowIcon(windowIcon());
        // the looks as in the main window: its style sheet on the body, that of WdgMainGraph on
        // the panorama (the caption strip, a child of the window itself, keeps its own)
        w->body->setStyleSheet(styleSheet());
        pGraph->setStyleSheet(Theme::resolve(ui->WdgMainGraph->styleSheet()));
        w->onClose = [this]() { QTimer::singleShot(0, this, [this]() { panPopOut(false); }); };
        const int i = gl->indexOf(pGraph);
        gl->removeWidget(pGraph);
        gl->insertWidget(qMax(0, i), panPlaceholder, 1);
        panPlaceholder->show();
        w->body->layout()->addWidget(pGraph);           // straight from the main window into it
        panWindow = w;
        const QByteArray g = QByteArray::fromBase64(st.value("PanWindow/Geometry").toByteArray());
        if(g.isEmpty() || !w->restoreGeometry(g))
            w->setGeometry(was.translated(30, 30));     // the first time: about where it was
        w->show();
        w->raise();
        w->activateWindow();
        pGraph->setFloating(true);                      // v359: the arrow down-left, one row
    }
    else
    {
        PanWindow *w = panWindow;
        panWindow = nullptr;
        st.setValue("PanWindow/Geometry", w->saveGeometry().toBase64());
        w->body->layout()->removeWidget(pGraph);
        const int i = gl->indexOf(panPlaceholder);
        gl->removeWidget(panPlaceholder);
        panPlaceholder->hide();
        gl->insertWidget(qMax(0, i), pGraph, 1);        // straight back into the main window
        pGraph->setStyleSheet(QString());
        w->shuttingDown = true;
        w->hide();
        w->deleteLater();
        pGraph->setFloating(false);                     // v359: two rows again
        if(remember && isMinimized())                   // v359: the main window back first (AetherSDR)
        {
            setWindowState((windowState() & ~Qt::WindowMinimized) | Qt::WindowActive);
            show();
            raise();
            activateWindow();
        }
    }
    if(remember)
        st.setValue("PanWindow/Floating", out);
    qInfo("panorama: %s", out ? "popped out" : "docked");
    QTimer::singleShot(0, this, [this]() { pGraph->show(); });
}

// v329: the start without a visible redraw (a slow tablet showed the window first in other
// colours, then repainted it): the main window is cloaked by DWM (DWMWA_CLOAK = 13: it is laid
// out and painted, but not on the screen) from its first show until the panorama has painted
// two frames (its own colours, the settings read), 3 s at most
void cloakUntilPainted(QWidget *w, Panarama *pan)
{
    if(!pDwmSetWindowAttribute())
        return;
    const HWND h = reinterpret_cast<HWND>(w->winId());
    BOOL on = TRUE;
    if(FAILED(pDwmSetWindowAttribute()(h, 13, &on, sizeof(on))))
        return;
    QElapsedTimer *since = new QElapsedTimer;
    since->start();
    QTimer *t = new QTimer(w);
    QPointer<Panarama> p(pan);
    QObject::connect(t, &QTimer::timeout, w, [w, t, p, since]() {
        const int frames = p ? p->framesPainted : 0;
        if(frames < 2 && since->elapsed() < 3000)
            return;
        t->stop();
        t->deleteLater();
        BOOL off = FALSE;
        pDwmSetWindowAttribute()(reinterpret_cast<HWND>(w->winId()), 13, &off, sizeof(off));
        qInfo("start: the window shown %lld ms after its show, panorama frames %d", (long long)since->elapsed(), frames);
        delete since;
    });
    t->start(30);
}
#endif

// AetherSDR applyWindowsCaptionStyles + applyWindowsFrameColor
void MicronSDR::applyWindowsCaption()
{
#ifdef Q_OS_WIN
    if(!windowFlags().testFlag(Qt::ExpandedClientAreaHint))
        return;
    HWND hwnd = reinterpret_cast<HWND>(winId());
    if(!hwnd)
        return;
    // the minimize / maximize boxes: taskbar-click minimize, Win+Up and snap-to-maximize need them
    const LONG_PTR style = GetWindowLongPtr(hwnd, GWL_STYLE);
    const LONG_PTR desired = style | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX;
    if(style != desired)
    {
        SetWindowLongPtr(hwnd, GWL_STYLE, desired);
        SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER
                     | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
    // Windows 11: the thin system border in the colour of the window (DWMWA_BORDER_COLOR = 34);
    // v362: the theme's field (AetherSDR applyWindowsFrameColor: color.background.app) - it was the
    // grey of the old look, a light line round the window at the left, right and bottom
    if(QOperatingSystemVersion::current() >= QOperatingSystemVersion::Windows11 && pDwmSetWindowAttribute())
    {
        const QColor bg = Theme::qcolor("color.background.app");
        const COLORREF border = RGB(bg.red(), bg.green(), bg.blue());
        pDwmSetWindowAttribute()(hwnd, 34, &border, sizeof(border));
    }
#endif
}

// v362: the whole window filled with the theme's field first (AetherSDR MainWindow::paintEvent):
// no edge pixel of the window left unpainted (the light canvas showed at the left, right and
// bottom edges)
void MicronSDR::paintEvent(QPaintEvent *event)
{
    QPainter p(this);
    p.setCompositionMode(QPainter::CompositionMode_Source);
    p.fillRect(rect(), Theme::qcolor("color.background.app"));
    QWidget::paintEvent(event);
}

// AetherSDR MainWindow::nativeEvent (builds 625 .. 710 of its ANAN fork)
bool MicronSDR::nativeEvent(const QByteArray &eventType, void *message, qintptr *result)
{
#ifdef Q_OS_WIN
    MSG *msg = static_cast<MSG *>(message);
    const bool expanded = windowFlags().testFlag(Qt::ExpandedClientAreaHint);
    const bool win10 = QOperatingSystemVersion::current() < QOperatingSystemVersion::Windows11;
    // Under the expanded client area Qt 6.12 answers WM_NCHITTEST by turning the live
    // mouse-button state into synthetic presses (doubled clicks, menus closing as they open):
    // answered here - the resize band at the edges, client area everywhere else
    if(msg && result && expanded && msg->message == WM_NCHITTEST)
    {
        RECT wr{};
        GetWindowRect(msg->hwnd, &wr);
        int bx = 0, by = 0;
        if(!IsZoomed(msg->hwnd) && !isFullScreen())
            frameBorder(msg->hwnd, &bx, &by);
        const int x = (short)LOWORD(msg->lParam), y = (short)HIWORD(msg->lParam);
        LRESULT hit = HTCLIENT;
        if(bx > 0 && by > 0 && x >= wr.left && x < wr.right && y >= wr.top && y < wr.bottom)
        {
            // the top band is half as high: the buttons of the top panel (24 px) begin there
            const bool left = x < wr.left + bx, right = x >= wr.right - bx;
            const bool top = y < wr.top + qMax(1, by/2), bottom = y >= wr.bottom - by;
            if(left)
                hit = top ? HTTOPLEFT : bottom ? HTBOTTOMLEFT : HTLEFT;
            else if(right)
                hit = top ? HTTOPRIGHT : bottom ? HTBOTTOMRIGHT : HTRIGHT;
            else if(top)
                hit = HTTOP;
            else if(bottom)
                hit = HTBOTTOM;
        }
        *result = hit;
        return true;
    }
    // Activation repaints the non-client caption strip, which here is under the top panel (a
    // flash of the caption colour): the state is updated, the strip not painted (lParam -1)
    if(msg && result && expanded && msg->message == WM_NCACTIVATE)
    {
        *result = DefWindowProc(msg->hwnd, WM_NCACTIVATE, msg->wParam, -1);
        return true;
    }
    // v343: the full screen - no non-client area at all: the client area is the whole window
    // (the monitor). Qt's expanded client area left the frame inset on the native side while Qt
    // drew and hit-tested from the window's corner: the window not quite full, the mouse a few
    // pixels off (the button left of the one under the mouse)
    if(msg && result && expanded && msg->message == WM_NCCALCSIZE && msg->wParam
       && (isFullScreen() || property("fsActive").toBool()))
    {
        *result = 0;
        return true;
    }
    // Windows 11, normal state: the native client area is inset by exactly the frame Qt counts
    // with (left / right / bottom; the top stays the window's top), so Windows and Qt agree on
    // the size and the blit swap chain of the panorama is not stretched
    if(msg && result && expanded && msg->message == WM_NCCALCSIZE && msg->wParam && !win10
       && !IsZoomed(msg->hwnd) && !isFullScreen())
    {
        NCCALCSIZE_PARAMS *params = reinterpret_cast<NCCALCSIZE_PARAMS *>(msg->lParam);
        // Qt's client rectangle in native pixels, inside the old window rectangle: its geometry
        // mapped as Qt maps it (from the origin of its screen, by the device pixel ratio)
        QRect qtClient;
        if(windowHandle() && windowHandle()->screen())
        {
            const QRect g = windowHandle()->geometry();
            const QRect sg = windowHandle()->screen()->geometry();
            const qreal dpr = windowHandle()->devicePixelRatio();
            MONITORINFO mi;
            mi.cbSize = sizeof(mi);
            HMONITOR mon = MonitorFromWindow(msg->hwnd, MONITOR_DEFAULTTONEAREST);
            if(mon && GetMonitorInfo(mon, &mi) && dpr > 0.0)
                qtClient = QRect(mi.rcMonitor.left + qRound((g.x() - sg.x()) * dpr),
                                 mi.rcMonitor.top + qRound((g.y() - sg.y()) * dpr),
                                 qRound(g.width() * dpr), qRound(g.height() * dpr));
        }
        const RECT &oldWindow = params->rgrc[1];
        const int insetLeft = qtClient.left() - oldWindow.left;
        const int insetRight = oldWindow.right - (qtClient.right() + 1);
        const int insetTop = qtClient.top() - oldWindow.top;
        const int insetBottom = oldWindow.bottom - (qtClient.bottom() + 1);
        auto plausible = [](int v) { return v >= 0 && v <= 32; };
        if(qtClient.isValid() && plausible(insetLeft) && plausible(insetRight)
           && plausible(insetTop) && plausible(insetBottom))
        {
            RECT &client = params->rgrc[0];
            client.left += insetLeft;
            client.right -= insetRight;
            client.bottom -= insetBottom;
            *result = 0;
            return true;
        }
    }
    // Windows 10: the frame Qt leaves at the left, right and bottom is painted as a light strip -
    // the whole window is client area, inset only while maximized (nothing past the screen edge)
    if(msg && result && expanded && msg->message == WM_NCCALCSIZE && msg->wParam && win10)
    {
        if(IsZoomed(msg->hwnd) && !isFullScreen())
        {
            int bx = 0, by = 0;
            frameBorder(msg->hwnd, &bx, &by);
            RECT &client = reinterpret_cast<NCCALCSIZE_PARAMS *>(msg->lParam)->rgrc[0];
            client.left += bx;
            client.top += by;
            client.right -= bx;
            client.bottom -= by;
        }
        *result = 0;
        return true;
    }
#endif
    return QWidget::nativeEvent(eventType, message, result);
}

// The buttons (v296, after AetherSDR, styles/micronsdr.qss): the ordinary ones look like the
// filter preset buttons of its RX Control applet; the small helper buttons (the VFO helpers, the
// quick memory arrows, the buttons of the left panel) like the HAM band buttons of its bottom
// panel - they get the property small = true here, the style sheet does the rest.
void MicronSDR::setupButtonStyles()
{
    QPushButton *small[] = {
        // the VFO helpers
        ui->pbAtoB, ui->pbSplit, ui->pbAswapB, ui->pbAfromB, ui->pbRx2,
        ui->pbVfoA, ui->pbVfoB, ui->pbLock, ui->pbVfoB_Up_Band, ui->pbVfoB_Down_Band,
        // the quick frequency memory
        ui->pbFdown, ui->pbFlist, ui->pbFup,
        // the left panel
        ui->pbMemUpFreq, ui->pbMemDownFreq, ui->pbEqOn, ui->pbEqRx, ui->pbEqTx,
        ui->pbBal1, ui->pbBal2, ui->pbRitReset, ui->pbXitReset,
        ui->pbSql, ui->pbGate, ui->pbComp, ui->pbCpdr };
    for(QPushButton *b : small)
        b->setProperty("small", true);

    // The frequency digits of VFO A (the Didgit overlays keep their own sheets, see Didgit::apply):
    // none of the window's button style (v296), the font size of the form kept - from the property
    // digitPt of the form (v317: font() is no help here, the application style sheet has already
    // given the buttons its 10 px while the form was set up) - on the field of their panel
    // (widget_24 / widget_25), as in v295
    QPushButton *digits[] = {
        ui->pbDg0, ui->pbDg1, ui->pbDg2, ui->pbDg3, ui->pbDg4, ui->pbDg5, ui->pbDg6, ui->pbDg7,
        ui->pbDg8, ui->pbDg9, ui->pushButton_15, ui->pushButton_16 };
    for(QPushButton *b : digits)
        b->setStyleSheet(Theme::resolve(QString(
            "QPushButton { font-size: %1pt; font-weight: normal; border: 0px; border-radius: 0px; padding: 0px;"
            " background: {{color.gray.950}}; }\n"
            "QPushButton:hover, QPushButton:pressed, QPushButton:checked { background: {{color.gray.950}}; }\n"
            "QPushButton:disabled { background: {{color.gray.950}}; color: {{color.gray.500}}; }")
            .arg(b->property("digitPt").toInt() > 0 ? b->property("digitPt").toInt() : 36)));
}

// The band buttons (160M .. GEN): each as long as the style sheet's max-width (#widget_6 QPushButton
// in the window's style sheet), the group at the right (an expanding space before it takes the
// rest). A narrower window takes the space first, then shrinks the buttons (down to their text).
void MicronSDR::setupBandGroup()
{
    for(QPushButton *b : ui->widget_6->findChildren<QPushButton *>())
    {
        b->ensurePolished();                        // the style sheet's max-width is set now
        b->setSizePolicy(QSizePolicy::Expanding, b->sizePolicy().verticalPolicy());
    }
    // the space before the band group not expanding (v311, as v304): the buttons get their full
    // length first, the space only what is left; the buttons shrink only when there is no room
    ui->horizontalLayout_8->insertSpacerItem(0, new QSpacerItem(0, 0, QSizePolicy::Preferred, QSizePolicy::Minimum));

    // the filter width buttons (pbF0 .. pbF8) the same way (v299): their max-width in the window's
    // style sheet, the group at the right
    for(QPushButton *b : { ui->pbF0, ui->pbF1, ui->pbF2, ui->pbF3, ui->pbF4, ui->pbF5, ui->pbF6, ui->pbF7, ui->pbF8 })
    {
        b->ensurePolished();
        b->setSizePolicy(QSizePolicy::Expanding, b->sizePolicy().verticalPolicy());
    }
    ui->horizontalLayout_18->insertSpacerItem(0, new QSpacerItem(0, 0, QSizePolicy::Expanding, QSizePolicy::Minimum));

    // the panorama buttons L and << (pbLpan, pbMemPan): a group of their own after it (v304). L
    // square, as wide as it is high; the space between the groups as wide as L
    QGridLayout *g = ui->gridLayout_9;
    ui->pbLpan->ensurePolished();
    const int h = qBound(ui->pbLpan->minimumHeight(), ui->pbLpan->sizeHint().height(), ui->pbLpan->maximumHeight());
    ui->pbLpan->setFixedWidth(h);
    g->removeWidget(ui->pbLpan);
    g->removeWidget(ui->pbMemPan);
    // the space column: the grid adds its spacing on one side of it, the space makes up the rest
    g->addItem(new QSpacerItem(qMax(0, h - qMax(0, g->horizontalSpacing())), 0, QSizePolicy::Fixed, QSizePolicy::Minimum), 0, 17);
    g->addWidget(ui->pbLpan, 0, 18);
    g->addWidget(ui->pbMemPan, 0, 19);
}

// The group BIN / NR / NB / NB2 / ANF / 3D / WB (widget_21): its centre under the centre of the
// frequency display of VFO A above (widget_2). When the window gets narrow and the group would
// come near the left part of the row (RIT / XIT / Step / AGC, widget_19), it moves right, keeping
// a space as wide as one of its buttons between them. A space (CentreGap) before the group, sized
// on every move / resize of the display or of the row (v300).
void MicronSDR::setupNoiseGroup()
{
    noiseGap = new CentreGap;
    ui->horizontalLayout_6->insertItem(ui->horizontalLayout_6->indexOf(ui->widget_21), noiseGap);
    for(QWidget *w : { ui->widget_2, ui->widget_17, ui->widget_19 })
        w->installEventFilter(new ResizeWatcher(w, [this]() { alignNoiseGroup(); }));
}

void MicronSDR::alignNoiseGroup()
{
    if(!noiseGap)
        return;
    QWidget *row = ui->widget_17;
    // the centre of the display, in the row
    const int c2 = ui->widget_2->mapTo(window(), ui->widget_2->rect().center()).x()
                 - row->mapTo(window(), QPoint(0, 0)).x();
    // the buttons of the group inside widget_21: their left and right edges
    int bL = INT_MAX, bR = INT_MIN, bw = 0;
    for(QWidget *b : { (QWidget *)ui->pbBin, (QWidget *)ui->pbNr, (QWidget *)ui->pbNb, (QWidget *)ui->pbNb2,
                       (QWidget *)ui->pbAnf, (QWidget *)ui->pb3D, (QWidget *)ui->pbWB })
    {
        if(b->isHidden())
            continue;
        bL = qMin(bL, b->geometry().left());
        bR = qMax(bR, b->geometry().right() + 1);
        if(b != ui->pbNr)
            bw = qMax(bw, b->width());          // one button of the group (NR is the wide one)
    }
    if(bL == INT_MAX)
        return;
    // the right edge of what the left part shows
    int cR = 0;
    for(QWidget *w : { (QWidget *)ui->pbXitOn, (QWidget *)ui->horizontalWidget_3, (QWidget *)ui->horizontalWidget_2,
                       (QWidget *)ui->pbRitOn })
        if(!w->isHidden())
            cR = qMax(cR, w->mapTo(row, QPoint(w->width(), 0)).x());
    // the group starts at end19 + spacing + the gap
    const int start = ui->widget_19->geometry().right() + 1 + qMax(0, ui->horizontalLayout_6->spacing());
    const int minW = qMax(0, cR + bw - bL - start);
    const int hintW = qMax(minW, c2 - (bL + bR) / 2 - start);
    if(minW != noiseGap->minW || hintW != noiseGap->hintW)
    {
        noiseGap->minW = minW;
        noiseGap->hintW = hintW;
        ui->horizontalLayout_6->invalidate();
    }
}

// The slider group of the second row (VOL / monitor, RF, Drive, MIC / Speed): each slider as long
// as the style sheet's max-width (QSlider#slVol ... in the window's style sheet), the group at the
// right (an expanding space after the left part takes the rest). A narrower window takes the
// space first, then shrinks the sliders (down to their minimum, as before), so the window gets as
// narrow as it did.
void MicronSDR::setupSliderGroup()
{
    QSlider *sliders[] = { ui->slVol, ui->slMonVol, ui->slAgc, ui->slDrive, ui->slMic, ui->slSpeed };
    for(QSlider *sl : sliders)
    {
        sl->ensurePolished();                       // the style sheet's max-width is set now
        sl->setSizePolicy(QSizePolicy::Expanding, sl->sizePolicy().verticalPolicy());
    }
    // the labels and the spin box beside the sliders: their own width
    for(QWidget *w : { (QWidget *)ui->lbMic, (QWidget *)ui->label_20, (QWidget *)ui->sbSWSpeed })
        w->setSizePolicy(QSizePolicy::Fixed, w->sizePolicy().verticalPolicy());
    // v371: the same gaps everywhere, those of VOL and RF: 10 px from a label to its slider and from
    // a slider to the next label (the layout's 6 + 4 px of the label's own margins); the MIC
    // label had 4 px to its slider and up to 30 px of the stacked page's slack before it
    for(QLabel *l : { ui->label, ui->label_2, ui->label_7, ui->lbMic, ui->label_20 })
        l->setContentsMargins(4, 0, 4, 0);
    for(QLayout *l : { ui->page_9->layout(), ui->page_10->layout() })
    {
        l->setSpacing(6);                           // as the group's layout
        QMargins m = l->contentsMargins();
        m.setRight(0);                              // v374: the gap to Play is the spacer below
        l->setContentsMargins(m);
    }
    // the stacked pages (VOL / monitor, MIC / Speed): as wide as the page shown (fitSliderStack)
    for(QStackedWidget *sw : { ui->swVolume, ui->swMicSpeed })
    {
        sw->setSizePolicy(QSizePolicy::Expanding, sw->sizePolicy().verticalPolicy());
        fitSliderStack(sw);
        QObject::connect(sw, &QStackedWidget::currentChanged, sw, [this, sw]() { fitSliderStack(sw); });
    }
    // the space between the left part and the group
    ui->horizontalLayout_2->insertSpacerItem(ui->horizontalLayout_2->indexOf(ui->label),
                                             new QSpacerItem(0, 0, QSizePolicy::Expanding, QSizePolicy::Minimum));
    // v374: the group further left - 50 px from the last slider (MIC, or Drive in CW) to Play, five
    // times the 10 px before: a fixed 44 px spacer and the layout's 6 (none around a spacer)
    ui->horizontalLayout_2->insertSpacerItem(ui->horizontalLayout_2->indexOf(ui->pbVoicePlay),
                                             new QSpacerItem(44, 0, QSizePolicy::Fixed, QSizePolicy::Minimum));
}

// v371 / v373: a stacked page (VOL / monitor, MIC / Speed) as wide as the page shown with its slider
// at full length (v371: that page's, not the widest one's - the slack of the MIC page was a gap; no
// 8 px more: VOL's slider was 4 px in); a label of fixed width counts with that width
void MicronSDR::fitSliderStack(QStackedWidget *sw)
{
    QWidget *pg = sw->currentWidget();
    QLayout *lay = pg ? pg->layout() : nullptr;
    if(!lay)
        return;
    int w = lay->contentsMargins().left() + lay->contentsMargins().right();
    int n = 0;
    for(int k = 0; k < lay->count(); k++)
    {
        QWidget *c = lay->itemAt(k)->widget();
        if(!c)
            continue;
        c->ensurePolished();
        w += (qobject_cast<QSlider *>(c) || c->maximumWidth() < QWIDGETSIZE_MAX) ? c->maximumWidth()
                                                                                : c->sizeHint().width();
        n++;
    }
    w += qMax(0, n - 1) * qMax(0, lay->spacing());
    if(w > 0 && w < QWIDGETSIZE_MAX)
        sw->setMaximumWidth(w);
}

// v373: the labels of the VOL group as wide as the widest text each can show - its names (VOL / CDC,
// Drive / Tone) and the values of its sliders while they move (100%, -60 dB) - plus their 4 px
// margins: no slider moves when a label's text changes (v374: the text at the right, against its
// slider: 10 px from the text to the slider whatever its length)
void MicronSDR::fixSliderLabels()
{
    auto widest = [](QLabel *lb, const QStringList &texts) {
        QFont f8 = lb->font();
        f8.setPointSize(8);                     // the names' and values' rich text is 8 pt
        const QFontMetrics a(lb->font()), b(f8);
        int w = 0;
        for(const QString &t : texts)
        {
            const QString plain = Qt::mightBeRichText(t) ? QTextDocumentFragment::fromHtml(t).toPlainText() : t;
            w = qMax(w, qMax(a.horizontalAdvance(plain), b.horizontalAdvance(plain)));
        }
        return w;
    };
    // the values a slider shows on its label (as SliderValueLabel: the number and its suffix; the
    // widest digit for every place)
    auto values = [](QSlider *sl, const QString &suffix, bool percent) {
        QStringList l;
        const int lo = percent ? 0 : sl->minimum(), hi = percent ? 100 : sl->maximum();
        for(int v : { lo, hi })
        {
            const QString n = QString::number(v);
            l << n + suffix << QString(n).replace(QRegularExpression("[0-9]"), "8") + suffix;
        }
        return l;
    };
    struct Item { QLabel *lb; QStringList texts; };
    const QList<Item> items = {
        { ui->label,    QStringList{ "VOL:", "CDC:" } + values(ui->slVol, "%", false) + values(ui->slMonVol, "%", false) },
        { ui->label_2,  QStringList{ "RF:" } + values(ui->slAgc, " dB", false) },
        { ui->label_7,  QStringList{ "Drive:", "Tone:" } + values(ui->slDrive, "%", false) },
        { ui->lbMic,    QStringList{ "MIC:" } + values(ui->slMic, "%", true) },
        { ui->label_20, QStringList{ "Speed:" } } };
    for(const Item &it : items)
    {
        it.lb->ensurePolished();
        const QMargins m = it.lb->contentsMargins();
        it.lb->setFixedWidth(widest(it.lb, it.texts + QStringList{ it.lb->text() }) + 2 + m.left() + m.right());
        it.lb->setAlignment(Qt::AlignRight | Qt::AlignVCenter);   // v374: against its slider
    }
    for(QStackedWidget *sw : { ui->swVolume, ui->swMicSpeed })
        fitSliderStack(sw);
}

// The WB window (wideband bandscope, WbScope): it uses the device RX1 = the second receiver of the
// program. Opening: RX2 on -> remembered and switched off; the window above the main window (an
// owned window: the main window stays usable), the focus in it. Closing (its close button or WB
// again): RX1 off (WbScope), RX2 back on if it was on.
bool MicronSDR::wbOpen() const
{
    return pWb && wbVisible;
}

void MicronSDR::openWb(bool on)
{
    if(!on)
    {
        if(pWb && pWb->isVisible())
            pWb->close();               // -> wbShown(false)
        ui->pbWB->setChecked(false);
        return;
    }
    if(!pWb)
    {
        WbScope::Host h;
        // the receiver (VFO A) in device Hz (the DDS calibration)
        h.markerHz = [this]() {
            return double(pGraph->pGl->GetDDSFreq() + pGraph->pGl->GetFilter()) * pSdrCtrl->frequencyCalibration();
        };
        // double-click: the receiver to that frequency (the panorama follows)
        h.tune = [this](double hz) {
            const double cal = pSdrCtrl->frequencyCalibration();
            const int f = qRound(hz / (cal > 0.0 ? cal : 1.0));
            if(f > 0)
                OnChangeStationFreq(f);
        };
        // the look of the panorama: its spectrum colours (as Panarama::ChangedAlphaColorSp: the
        // transparency from the sliders) and its waterfall palette
        h.style = [this](WbStyle &st) {
            PanoramOpt *o = pGraph->pGl->pPanOpt;
            st.line = o->pColorLineLines->getColor();
            st.line.setAlpha(o->ui.slTrancpSpectrum->value());
            st.fill = o->pColorLineSpectrum->getColor();
            st.fill.setAlpha(o->ui.slTrancpTop->value());
            st.top = o->pColorGradTop->getColor();
            st.top.setAlpha(o->ui.slSpGradSaturation->value());
            st.bot = o->pColorGradBot->getColor();
            st.bot.setAlpha(o->ui.slSpGradBrightness->value());
            st.gradient = o->ui.cbPanType->currentIndex() != LINES;
            st.palette = qMax(0, o->ui.cbWfMode->currentIndex());
        };
        h.labelShift = [this]() { return pGraph->pGl->labelShiftFromFpga(); };
        pWb = new WbScope(pSdrCtrl->pTrx, h, this);     // owned: always above the main window
        pWb->setWindowIcon(windowIcon());
        connect(pWb, &WbScope::shown, this, [this](bool s) { wbShown(s); });
    }
    if(!wbVisible)
    {
        // RX1 is the window's: RX2 off first, remembered
        wbRx2Was = rx2Running;
        if(rx2Running)
            OnRx2(false);
        pWb->show();
    }
    else if(pWb->isMinimized())
        pWb->showNormal();
    pWb->raise();
    pWb->activateWindow();
    ui->pbWB->setChecked(true);
}

void MicronSDR::wbShown(bool on)
{
    wbVisible = on;
    ui->pbWB->setChecked(on);
    if(on)
        return;
    // the window closed: RX1 is free again (WbScope switched it off), RX2 back as it was
    if(wbRx2Was)
    {
        wbRx2Was = false;
        OnRx2(true);
    }
}

// the Drive slider: the Drive (every transmission) or the TONE level - left click on its label
void MicronSDR::setDriveTarget(bool tone)
{
    driveTone = tone;
    const QString name = tone ? "<span style=\"font-size:8pt; color:#ffb050;\">Tone:</span>"
                              : "<span style=\"font-size:8pt;\">Drive:</span>";
    ui->label_7->setProperty("sliderName", name);
    ui->label_7->setProperty("sliderFormat", tone ? "<span style=\"font-size:8pt; color:#ffb050;\">%1</span>"
                                                  : "<span style=\"font-size:8pt;\">%1</span>");
    ui->label_7->setText(name);
    const QString tip = tone ? "Tone: the transmitter level for TONE, per band (click: Drive)"
                             : "Drive: the transmitter level for every transmission except TONE, per band (click: Tone)";
    ui->label_7->setToolTip(tip);
    ui->slDrive->setToolTip(tip);
    driveSlot = -1;                     // the slider shows the value of the target now
    updateTxLevel();
}

int MicronSDR::toneLevel()
{
    return toneBand[driveSlotOf(txFreqNow())];
}

void MicronSDR::setToneLevel(int v)
{
    toneBand[driveSlotOf(txFreqNow())] = qBound(0, v, 99);
    driveSlot = -1;
    updateTxLevel();
}


// ---- the spots of the network on the panorama (SpotNet, Options -> Spots) ------------------------

// my call for the DX cluster login: the one of the FTX / JS8 window
QString MicronSDR::spotsMyCall() const
{
    QSettings st(QDir::homePath() + "/MicronSDR/Options.ini", QSettings::IniFormat);
    QString c = st.value("FT/MyCall", "").toString().trimmed();
    if(c.isEmpty())
        c = st.value("JS8/MyCall", "").toString().trimmed();
    return c.toUpper();
}

void MicronSDR::spotsInit()
{
    pSpots = new SpotNet(this);
    pSpots->setMyCall(spotsMyCall());
    pSpots->loadSettings();
    spotsToUi();
    connect(pSpots, &SpotNet::spotsChanged, this, [this]() { spotsToPanorama(); });
    connect(pSpots, &SpotNet::status, this, [this](QString cl, QString fd) {
        pOpt->lbSpCluster->setText(cl);
        pOpt->lbSpFeeds->setText(fd);
    });
    connect(pGraph->pGl, &Panarama::spotClicked, this, &MicronSDR::onSpotClicked);
    // the settings: the cluster ones with Connect (and the check box), the others at once
    connect(pOpt->chbSpCluster, &QCheckBox::toggled, this, [this]() { spotsFromUi(true); });
    connect(pOpt->pbSpConnect, &QPushButton::clicked, this, [this]() {
        if(!pOpt->chbSpCluster->isChecked())
            pOpt->chbSpCluster->setChecked(true);      // (-> spotsFromUi)
        else
            spotsFromUi(true);
    });
    for(QCheckBox *c : { pOpt->chbSpPota, pOpt->chbSpSota, pOpt->chbSpPsk, pOpt->chbSpShow, pOpt->chbSpSetMode })
        connect(c, &QCheckBox::toggled, this, [this]() { spotsFromUi(false); });
    for(QSpinBox *b : { pOpt->sbSpMaxAge, pOpt->sbSpLanes })
        connect(b, QOverload<int>::of(&QSpinBox::valueChanged), this, [this]() { spotsFromUi(false); });
    connect(pOpt->cbSpSize, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() { spotsFromUi(false); });
    for(int k = 0; k < SpotNet::KINDS; k++)
        connect(pOpt->pbSpColor[k], &QPushButton::clicked, this, [this, k]() {
            SpotNet::Config c = pSpots->config();
            const QColor col = QColorDialog::getColor(c.color[k], pOpt, QString("The colour of the %1 spots").arg(SpotNet::kindName(k)));
            if(!col.isValid())
                return;
            c.color[k] = col;
            pSpots->setConfig(c);
            pSpots->saveSettings();
            spotsColorButtons();
            spotsToPanorama();
        });
    connect(pOpt->pbSpColorDef, &QPushButton::clicked, this, [this]() {
        SpotNet::Config c = pSpots->config();
        for(int k = 0; k < SpotNet::KINDS; k++)
            c.color[k] = SpotNet::defaultColor(k);
        pSpots->setConfig(c);
        pSpots->saveSettings();
        spotsColorButtons();
        spotsToPanorama();
    });
    // every second: the band of the receiver (PSK Reporter); every 5 s: the fading
    spotTimer = new QTimer(this);
    spotTimer->setInterval(1000);
    connect(spotTimer, &QTimer::timeout, this, [this]() {
        pSpots->setDialHz(pGraph->pGl->GetDDSFreq() + pGraph->pGl->GetFilter());
        static int n = 0;
        if(++n % 5 == 0 && !pSpots->spots().isEmpty())
            spotsToPanorama();
    });
    spotTimer->start();
    spotsToPanorama();
}

void MicronSDR::spotsToUi()
{
    spotUiLoading = true;
    const SpotNet::Config &c = pSpots->config();
    pOpt->chbSpCluster->setChecked(c.cluster);
    pOpt->cbSpHost->setEditText(c.host);
    pOpt->sbSpPort->setValue(c.port);
    pOpt->leSpLogin->setText(c.login);
    pOpt->pteSpCmds->setPlainText(c.commands.join('\n'));
    pOpt->chbSpPota->setChecked(c.pota);
    pOpt->chbSpSota->setChecked(c.sota);
    pOpt->chbSpPsk->setChecked(c.psk);
    pOpt->chbSpShow->setChecked(c.show);
    pOpt->sbSpMaxAge->setValue(c.maxAgeMin);
    pOpt->sbSpLanes->setValue(c.lanes);
    pOpt->cbSpSize->setCurrentIndex(c.size);
    pOpt->chbSpSetMode->setChecked(c.setMode);
    pOpt->lbSpCluster->setText(pSpots->clusterStatus().isEmpty() ? QString("DX cluster: off") : pSpots->clusterStatus());
    pOpt->lbSpFeeds->setText(pSpots->feedStatus().isEmpty() ? QString("Feeds: off") : pSpots->feedStatus());
    spotsColorButtons();
    pGraph->pGl->setSpotStyle(c.show, c.size, c.lanes);
    spotUiLoading = false;
}

void MicronSDR::spotsColorButtons()
{
    const SpotNet::Config &c = pSpots->config();
    for(int k = 0; k < SpotNet::KINDS; k++)
        pOpt->pbSpColor[k]->setStyleSheet(QString("QPushButton { background: rgb(6, 12, 20); color: %1; border: 1px solid %1;"
                                                  " font-weight: bold; }").arg(c.color[k].name()));
}

// the widgets -> SpotNet (cluster: also the node, its login and commands - connected again)
void MicronSDR::spotsFromUi(bool cluster)
{
    if(spotUiLoading)
        return;
    SpotNet::Config c = pSpots->config();
    if(cluster)
    {
        c.cluster = pOpt->chbSpCluster->isChecked();
        c.host = pOpt->cbSpHost->currentText().trimmed();
        c.port = pOpt->sbSpPort->value();
        c.login = pOpt->leSpLogin->text().trimmed().toUpper();
        c.commands.clear();
        for(const QString &l : pOpt->pteSpCmds->toPlainText().split('\n'))
            if(!l.trimmed().isEmpty())
                c.commands << l.trimmed();
        pSpots->setMyCall(spotsMyCall());
        if(c.cluster)
        {
            // Connect pressed with the same settings: connected again
            SpotNet::Config off = pSpots->config();
            off.cluster = false;
            pSpots->setConfig(off);
        }
    }
    c.pota = pOpt->chbSpPota->isChecked();
    c.sota = pOpt->chbSpSota->isChecked();
    c.psk = pOpt->chbSpPsk->isChecked();
    c.show = pOpt->chbSpShow->isChecked();
    c.maxAgeMin = pOpt->sbSpMaxAge->value();
    c.lanes = pOpt->sbSpLanes->value();
    c.size = pOpt->cbSpSize->currentIndex();
    c.setMode = pOpt->chbSpSetMode->isChecked();
    pSpots->setConfig(c);
    pSpots->saveSettings();
    pGraph->pGl->setSpotStyle(c.show, c.size, c.lanes);
    spotsToPanorama();
}

// the spots -> the panorama: the colour of the kind, faded in the last quarter of the max age
// (as SDROxide, to 15 % at the end), the details for the tool tip
void MicronSDR::spotsToPanorama()
{
    if(!pSpots)
        return;
    const SpotNet::Config &c = pSpots->config();
    QVector<Panarama::SpotMark> marks;
    if(c.show)
    {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const double maxAge = c.maxAgeMin * 60000.0;
        for(const SpotNet::Spot &s : pSpots->spots())
        {
            const double age = qMax<double>(0.0, now - s.tMs);
            float a = 1.0f;
            if(age > maxAge * 0.75)
                a = (float)qBound(0.15, 1.0 - (age - maxAge * 0.75) / (maxAge * 0.25), 1.0);
            Panarama::SpotMark m;
            m.hz = s.hz;
            m.call = s.call;
            m.tag = SpotNet::kindName(s.kind);
            m.mode = s.mode;
            m.color = c.color[qBound(0, s.kind, SpotNet::KINDS - 1)];
            m.alpha = a;
            QStringList tip;
            tip << QString("<b>%1</b>  %2 kHz%3").arg(s.call.toHtmlEscaped())
                       .arg(s.hz / 1000.0, 0, 'f', 1).arg(s.mode.isEmpty() ? QString() : "  " + s.mode);
            QString src = QString("%1").arg(SpotNet::kindName(s.kind));
            if(!s.spotter.isEmpty())
                src += (s.kind == SpotNet::PSK ? " heard by " : " de ") + s.spotter.toHtmlEscaped();
            if(s.snr > -999)
                src += QString(", %1 dB").arg(s.snr);
            tip << src;
            if(!s.ref.isEmpty())
                tip << s.ref.toHtmlEscaped();
            if(!s.comment.isEmpty())
                tip << s.comment.toHtmlEscaped();
            if(!s.grid.isEmpty())
                tip << s.grid.toHtmlEscaped();
            const int min = (int)(age / 60000.0);
            tip << (min < 1 ? QString("now") : QString("%1 min ago").arg(min));
            m.tip = tip.join("<br>");
            marks << m;
        }
    }
    pGraph->pGl->setSpots(marks);
}

// a click on a spot box: its mode (Options -> Spots), then tuned to it as a click there
void MicronSDR::onSpotClicked(double hz, QString mode, QString call)
{
    if(TrxMode == TX || ftOn || !pSpots)
        return;
    if(pSpots->config().setMode)
    {
        const QString m = mode.trimmed().toUpper();
        const int cur = pModeBut->checkedId();
        int want = -1;
        if(m == "CW")
            want = (cur == CWL || cur == CWU) ? cur : CWU;
        else if(m == "SSB" || m == "PHONE")
            want = (hz < 10e6 && !(hz >= 5.25e6 && hz <= 5.45e6)) ? LSB : USB;     // 60 m: USB
        else if(m == "USB")
            want = USB;
        else if(m == "LSB")
            want = LSB;
        else if(m == "AM")
            want = AM;
        else if(m == "FM")
            want = FMN;
        else if(!m.isEmpty())
            want = DIGU;                // FT8, FT4, JS8, PSK, RTTY, ...: the data modes
        if(want >= 0 && want != cur && pModeBut->button(want))
            OnChangeMode(want);
    }
    pGraph->pGl->tuneToHz(hz);
    qDebug().noquote() << "Spots: tuned to" << call << QString::number(hz / 1000.0, 'f', 1) << "kHz" << mode;
}
