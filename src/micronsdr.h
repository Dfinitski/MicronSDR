#ifndef MICRONSDR_H
#define MICRONSDR_H

#include "Version.h"          // MICRON_BUILD: the build version (the window title, About)
#include <atomic>
#include <search.h>
#include <vector>
#include <QtGlobal>

#include <QtWidgets>
#include <QtWidgets/QWidget>
#include <QtConcurrent/qtconcurrentrun.h>

#include <QMainWindow>
#include <QHash>
#include <QActionGroup>
#include <QList>
#include <QMenu>

#include "FreqScale/Didgit.h"
#include "Options.h"
#include "DspUnit.h"
#include "NrSettings.h"
#include "NrSettingsWindow.h"
#include "FdvUnit.h"
#include "FtUnit.h"
#include "PsUnit.h"
#include "PsWindow.h"
#include "WdgGraph.h"
#include "WdgMem.h"
#include "About.h"
#include "Defines.h"
#include "FreqScale/Didgit.h"
#include "SdrPlugin/SdrPlugin.h"
#include "SdrPlugin/PortAudio/pa19.h"
#ifdef Q_OS_WIN
#include "Valcoder/Panel.h"
#endif
#include "CalibrateSC/progresscalibrate.h"
#include "Cat/CatManager.h"
#include "CalibrateSC/progresscalibrate.h"
#include "SmeterGUI/SMeterSDR.h"
#include "S-Meter/S_Meter.h"
#include "Vac.h"
#include "scale/Scale.h"
#include "AudioThread.h"
#include "Wav/VoiceRecorderWave.h"
#include "Timer/Timer.h"
#include "PanaramDefines.h"

using namespace QtConcurrent;


#define TX_ZERO_IN_BUFS			2
#define TX_ZERO_BUFS			2

#define MAX_FREQ_MEMORIES		16
#define NOMINAL_OUT_VOLTAGE 	1.3

#define NUMS_SAMPLES_FOR_MEANE	21

#define MUTE_TX_RX 5

//class QextSerialPort;
class CatManager;
class WbScope;                     // WbScope.h: the WB window
class CentreGap;                   // micronsdr.cpp: the space before the BIN / NR ... group
class TciServer;
class FtPanel;
class Js8Panel;
class SpotNet;
class CwSender;
class CwPanel;
class CwDecoder;
class CwdPanel;
class RttyDecoder;
class RtdPanel;
class FdvPanel;
class QThread;
class AudioThread;

void DspCallBack(const void *In, void *Out, unsigned long FrameCount, void *UserData);
void audioCallBack4(const void *In, void *Out, unsigned long FrameCount, void *UserData);
void VacCallBack(const void *In, void *Out, unsigned long FrameCount, void *UserData);

namespace Ui {
class MicronSDR;
}
class MicronStatusBar;             // StatusBar.h

class MicronSDR : public QWidget
{
    Q_OBJECT
    friend void DspCallBack(const void *In, void *Out, unsigned long FrameCount, void *UserData);
    friend void audioCallBack4(const void *In, void *Out, unsigned long FrameCount, void *UserData);
    friend void VacCallBack(const void *In, void *Out, unsigned long FrameCount, void *UserData);
    friend class AudioThread;
    friend class Vac;
    friend class CatManager;
    friend class TciServer;
    CatManager *pCatManager;
    TciServer  *pTci;                  // remote control: TCI (Options -> Remote)
    ProgressCalibrate *pCalibrateSC;

    int SaveDDS;
    int SaveFilter;
    bool RxMuteStatus;

    Timer timerClickMem;
    Timer timerClickMode;
    Timer timerClickFilter;
    Timer timerChangePanelIF;
    Timer timerChangePanelFilterWidth;
    Timer timerChangePanelFilterShift;
    Timer timerChangePanelFilterLow;
    Timer timerChangePanelFilterHigh;

    QVector<float> vecRamp;
    int cntSwitchTxRx;
    int cntSwitchRxTx;
    bool isGenTx;
    bool pirateTx;                  // FreeDV callsign PIRATE (at the start): transmitting everywhere
    bool txAnywhere() const { return isGenTx || pirateTx; }
    bool isStarted;

public:
    explicit MicronSDR(QWidget *parent = 0);
    ~MicronSDR();

private:
    // ---- tuning memories (see "Tuning memories" in the .cpp)
    // frequency groups (band plan): 0 amateur, 1 broadcast, 2 other; mode groups: 0 AM/SAM/DSB,
    // 1 LSB/USB, 2 CWL/CWU, 3 NFM, 4 DIGL/DIGU, 5 FDV
    enum { FREQ_GROUPS = 3, MODE_GROUPS = 6 };
    enum { HAM_LAST_BAND = BAND10M };   // last amateur band button: the device works up to 35 MHz
    enum { BAND_COUNT = BANDGEN + 1, SWL_BANDS = 14, SWL_HF = 10, SWL_EXTRA_ID = BANDGEN + 1 };
    enum { BAND_LIVE, BAND_CROSS };
    struct TuneMem                      // -1 / 0 = not set
    {
        int freq;
        int mode;
        int step[MODE_GROUPS];          // Step menu index per mode group
        OPT_MODE modes[NUM_MODES];      // per mode: preamp, AGC, NR.., SQL, Gate, Comp, Cpdr, filter
        bool modesSet;
        int  rfGain;                    // RF slider (AGC input), 0 .. -60 dB; 1 = not set
        int  pitch;                     // CW tone: amateur frequencies only; -1 = not set
        int  att;                       // ATT (attenuator menu index) of the band; -1 = not set
        int  lna;                       // LNA button of the band: 0 / 1; -1 = not set
        // the view (button memories only): panorama centre (DDS), zoom and its pivot, band
        // scope rate and centre; zoom 0 = not set
        int    dds;
        double zoom, zpos;
        int    bsRate;
        qint64 bsCenter;
        // v341 (as AetherSDR's recall snapshot of a band button / quick memory): the volume, RIT
        // and XIT (on, Hz), split (the TX VFO: 0 A, 1 B) and the VFO B frequency, RX2 (on, its
        // volume and balance), the SSB TX filter (low, high Hz); -1 / 0 = not set
        int vol;
        int rit, ritHz, xit, xitHz;
        int split, vfoB;
        int rx2On, rx2Vol, rx2Bal;
        int txLo, txHi;
    };
    int     rxFocus;                    // active receiver: 0 = RX1, 1 = RX2
    TuneMem rxLive[2];                  // live state of the receiver that is not active
    int     rx2BandKey;                 // band of RX2 (rx2Key) - its change takes the RX1 settings
    DspUnit *dspRx() { return (rxFocus == 1 && dsp2Opened) ? pDsp2 : pDsp; }
    void    setRxFocus(int r);
    void    applyLive(const TuneMem &m);
    void    rx2TakeRx1Params();
    void    rx2FollowBand();
    int     rx2Key(int f);
    void    retuneRx2();
    void    updateRxFocusUi();
    int     txFocusBefore;              // active receiver before a transmission on the other one
    bool    txOnRx2;                    // transmitting with the RX2 settings
    int     txReceiver();
    int     powerPct[BAND_COUNT];       // power correction, % of Drive per band
    // Drive per band of the TX frequency (the last slot: outside the amateur bands), for every
    // mode including TONE / 2 TONE; the slider shows the one of the band transmitted on
    int     driveBand[BAND_COUNT + 1];
    int     toneBand[BAND_COUNT + 1];    // the TONE level, the same way (used only by TONE)
    bool    driveTone = false;           // the Drive slider sets the TONE level (left click on its label)
    void    setDriveTarget(bool tone);
public:
    int     toneLevel();                 // TCI tune_drive: the TONE level of the band transmitted on
    void    setToneLevel(int v);
private:
    int     driveSlot = -1;             // the slot the slider shows now
    int     driveSlotOf(int freq);
    void    updateTxLevel();
    enum { TX_BY_NONE = 0, TX_BY_PC, TX_BY_DEVICE };
    int     txInitiator;                // who started the transmission
    bool    txPcReq;                    // MOX or TONE pressed
    bool    txDevPtt;                   // UCP 42 from the device
    bool    txDevIgnore;                // UCP 42 high from our own PTT (echo / relay hang)
    bool    txBusy;
    void    txPcRequest();
    void    txUpdate();
    bool    txStartAllowed();
    void    txForceRx();
    void    sendTxIq(float *outL, float *outR, unsigned long n);
    int     txModeNow();
    int     txFreqNow();
    int     rx2Mem[BAND_COUNT];         // RX2 frequency per amateur band button (0 = none)
    void    saveRx2Mem();
    int     rx2LastBand;                // last amateur band RX2 was in (-1 = none)
    void    initVfoB();
    bool    rx2LiveValid;               // rxLive[1] holds prepared / last RX2 settings
    int     rx2LiveBand;                // band they belong to
    int     rx2Band;                    // amateur band of VFO B when RX2 was placed
    TuneMem btnMem[BAND_COUNT];         // band buttons 160 .. 6 m, GEN (2 m, 70 cm unused)
    // v340: the quick memories (side panel, button Quick Mem; as the band stack of AetherSDR):
    // each the frequency and the whole state a band button keeps (TuneMem, with the view)
    QVector<TuneMem> quickMem;
    QPushButton *pbQuickMem = nullptr;
    QWidget     *quickBox = nullptr;    // their buttons, in rows under Quick Mem
    void setupQuickMem();
    void addQuickMem();
    void recallQuickMem(int i);
    void rebuildQuickMem();
    void layoutQuickMem();
    TuneMem swlMem[SWL_BANDS];          // SWL buttons
    int  liveStep[MODE_GROUPS];         // the live Step per mode group
    enum { ZONE_SWL = 100 };            // memory zones: amateur band index, GEN, ZONE_SWL + SWL band
    int  curZone;                       // memory zone of the receiver (-1: set at the next tuning)
    int  zoneLastFreq;                  // its last frequency there
    int  zoneOf(int freq);
    TuneMem &zoneMem(int zone);
    bool memBusy;                       // loading a memory: no group switching meanwhile
    static void clearMem(TuneMem &m);
    static QString memToString(const TuneMem &m);
    static void memFromString(TuneMem &m, const QString &s);
    void captureMem(TuneMem &m, int freq);
    void captureView(TuneMem &m);      // the view: button memories only
    void applyRecallExtras(const TuneMem &m);  // v341: volume, RIT / XIT, split, VFO B, RX2, TX filter
    int  loadMem(const TuneMem &m, int band, int mode);
    void carryFilters(int from, int to);
    void saveMemories();
    void recallButton(const TuneMem &m, int freq);
    void applyLiveStep();
    void applyBandZone(int freq);
    void selectBand(int band, int how);
    static int  freqGroupOf(int freq);
    static int  modeGroupOf(int mode);
    static void hamBandRange(int band, int &lo, int &hi);
    static int  hamBandOf(int freq);    // band button by the band plan edges, -1 = none
    // SWL mode: the band buttons 160 .. 10 m become the broadcast band buttons (MW .. 19M)
    bool swlOn;
    int  layoutGroup;                   // frequency group the button layout was set for
    QPushButton *pbSwl;                 // the HF / SWL switch
    QString hfBandText[SWL_HF];
    QPushButton *pbSwlExtra[SWL_BANDS - SWL_HF];    // SWL mode only: 16M 15M 13M 11M
    static int swlButtonId(int i);      // SWL button index -> band button id
    static int swlIndexOfId(int id);    // band button id -> SWL button index, -1 = none
    static void swlRange(int i, int &lo, int &hi);
    static int  swlBandOf(int freq);
    void setSwlMode(bool on);
    void updateBandButtons();
    void tuneDdsBy(int StepFreq, int IntStepFreq);
    int flagLock;
    void setLock(int flags);
    int getLock() {return flagLock;};
    bool writeSettings();
    void loadConfigAndRestart(const QString &fileName, const QString &question);
    void restartProgram();
    bool skipSaveOnExit = false;     // Options -> Load: the settings of the file are put in place at the restart
    void readSettings();
    void closeEvent(QCloseEvent *event);
    void resizeEvent(QResizeEvent *event);
    void showEvent(QShowEvent *event);
    void paintEvent(QPaintEvent *event) override;    // v362: the window field (AetherSDR MainWindow::paintEvent)
    // the main window without the system title bar (the expanded client area, after AetherSDR):
    // the top panel moves it (double-click: maximize / restore), Windows keeps its frame (the
    // shadow, the rounded corners, the resize edges, snap); Minimize / Maximize / Close at the top right
    void changeEvent(QEvent *event) override;
    bool eventFilter(QObject *obj, QEvent *event) override;
    bool nativeEvent(const QByteArray &eventType, void *message, qintptr *result) override;
    void timerEvent(QTimerEvent *);
    void keyPressEvent(QKeyEvent *event);
    void keyReleaseEvent(QKeyEvent *event);

    int MainStep();
    int MainMod();
    int MainAGC();
    int MainSmeter();

    void calcVectorRamp(int samplerate, int silenceTime, int rampTime);

    int FreqNum;

    Ui::MicronSDR *ui;
    Vac	*pVac;
    AudioThread *pAudThr;
    int rxGlCnt;
    bool CalibrateSoundCard;
    double PhaseAccumulator;
    double PhaseAccumulator2;
    int RxInputSignal;
    double RxFreqSignal;
    int TxInputSignal;
    double MicScale;
    double DriveScale;
    double LineInGainScale;
    double MicGainScale;
    double ScaleOutBuffSCard;
    bool bSwapLineIn;
    bool bSwapLineOut;
    TRXMODE TrxMode;
    int BandModeChecked;
    bool StateTone;
    bool DspMute;
    // Audio codec of Micron-TRX (Options -> SDR -> Audio): microphone / speaker of the device;
    // the VOL slider (right click on VOL) for the sound card or for the codec speaker
    bool volCodec = false;              // VOL: the codec speaker volume (else the sound card)
    int  codecVolume = 50;              // the codec speaker volume, 0..100 (the level of the CDA samples)
    std::atomic<float> codecGain{0.5f}; // audio thread: codecVolume / 100, 0 while MUTE
    int  codecMonVolume = 30;           // the codec speaker monitor volume (TX), as the monitor slider
    std::atomic<float> codecMonGain{0.3f};  // audio thread: codecMonVolume / 100
    std::atomic<float> codecTrim{1.0f}; // audio thread: Options -> Audio codec: the level trim (linear)
    void applyCodec();                  // the Options checkboxes -> the device
    void sendCodecVolume();             // the codec speaker volume (0 while MUTE)
    void setVolTarget(bool codec);      // what VOL sets
    void onVolSlider(int v);            // the VOL slider moved
    void codecSpkOut(const float *l, const float *r, unsigned long n, float gain = -1.0f);  // audio thread: to the codec speaker
    void monitorOut(float *outL, float *outR, unsigned long n, float vol, float &env);   // audio thread: MON at a volume
    void codecMicIn(float *l, float *r, unsigned long n);  // audio thread: the codec microphone (if on)
    void codecMicDrain(unsigned long n);                   // audio thread: the microphone ring kept level
    int indexAgc;
    int agcOffLevel;                    // not used any more (was the RF level with AGC off)
    // RF slider = the input of the AGC against its characteristic: 0 .. RF_ATT_MIN dB per band
    // (OptBands[].RfGain); the AGC gain = Options max gain + RF (also with AGC off)
    enum { RF_ATT_MIN = -60 };
    void applyRfGain();
    // Auto RF (Options -> DSP -> AGC): RF = RF 0 floor - panorama noise floor, slowly
    void autoRfMeasure(double floorDb, float gain);
    double rfWantNoise(double floorRaw, double bw);
    void onRfSlider(int val);           // RF slider moved by hand / keys / encoder
    double rfAcc, rfFloorLast;
    int    rfN;
    qint64 rfWinMs;
    bool   rfMoving, rfFloorValid;
    double rfK;                         // learned: receiver noise (2.4 kHz, dBFS) - panorama floor
    // AGC settings per mode group (modeGroupOf: AM/SAM, LSB/USB, CW, FM, DIG, FDV): the widgets of
    // Options -> DSP show the group of the mode on now. The AGC speed (menu) is kept per mode in
    // OptBands[].Mode[] and set for all modes of the group together.
    struct AgcGrp { int maxGain, noise, lookMs; bool autoRf, norm; };
    AgcGrp agcGrp[MODE_GROUPS];
    int    agcGrpNow;                   // group shown in the widgets, -1 = none yet
    bool   agcGrpLoading;
    void   loadAgcGroup(int g);
    void   storeAgcGroup();
    bool   rfKValid;
    double rfKObsLast = 0.0;            // the last K seen (the log)
    // K far too low (from another device / config): the noise more than 6 dB above it all the
    // time for 20 s - K taken from the lowest of those (a passing signal does not do it)
    qint64 rfHighSinceMs = 0;
    double rfHighMin = 0.0;
    qint64 rfLogMs = 0;                 // the Auto RF log line every 5 s
    qint64 rfLearnHoldMs;
    float  rfLastGain;
    double rfLastBw;
    double Val160;
    double Val80;
    double Val60;
    double Val40;
    double Val30;
    double Val20;
    double Val17;
    double Val15;
    double Val12;
    double Val10;
    double Val6;
    double Val2;
    double Val07;
    Scale	*pVfoB;
    bool    VacEnable;
    PLUGIN_OPTIONS VacOpt;
    pa19	*pPaVac;
#ifdef Q_OS_WIN
    bool winEvent(MSG *msg, long *result);
    Panel *pPanel;
#endif
    int  UpdatesTimerID;
    QAbstractEventDispatcher * m_EvtDispatch;
    QextSerialPort 	*pPort;
    S_Meter 		*pSM;
    QButtonGroup 	*pTxSplitPb;
    OPT_BAND	OptBands[NUM_BANDS];
    int 		CurrentBandIndex;
    int			FilterPosFreq;
    QTimer *pTimerTxOutKeyer;
    Options *pOpt;
    About   *pAbout;
    QTimer  *pTimer;
    DspUnit *  pDsp;
    DspUnit *  pDspTx;            // transmitter DSP (WDSP TXA channel)
    // FreeDV (mode FDV, RX1 and the transmitter): libfdv.dll; the button FDV with its arrow
    // menu (RADE / 1600 / 700D / 700E), the callsign in Options -> Tx/Rx
    FdvUnit   *pFdv;
    // the NR button (v385, after AetherSDR): its arrow the method - NNR, DFNNR, NR2 (top to
    // bottom, NrParams::Method = QRxChain::NrType), the right mouse button the settings window.
    // The method and the settings are global (Options.ini [NR]), not per band / mode.
    QMenu     *pMenuNr = nullptr;
    QActionGroup *pAgNr = nullptr;
    int        nrType = NrParams::Nnr;
    NrParams   nrPar;
    NrSettingsWindow *pNrWin = nullptr;
    void       setNrType(int type);
    void       applyNr();               // nrType / nrPar to the receivers
    void       showNrSettings();
    QMenu     *pMenuFdv;
    QActionGroup *pAgFdv;
    bool       fdvTailing;          // PTT released: the end of the over (RADE EOO) still goes out
    qint64     fdvTailMs;
    QTimer    *fdvTailTimer;
    bool       fdvWarned;
    void       fdvSelectMode(int m);
    void       fdvUpdate();         // FreeDV receiver on / off by the mode of RX1
    bool       fdvTailWait();
    bool       fdvHoldPtt;          // the PC PTT holds the TX after the device PTT (end of over)
    void       fdvControls(bool fdv);
    void       fdvBand(int *lo, int *hi, int margin);
    void       fdvTxBand(int *lo, int *hi);
    // FT8 / FT4 / WSPR receiving (button FTX of the bottom bar, the mode in the window): the
    // window MicronSDR FTX Decoder (FtPanel, a window of its own), the decoders in FtUnit
    // (libftx.dll); the receiver in DIGU, the tuning only from the FT window, the rest of the
    // controls locked. JS8: the window MicronSDR JS8 Decoder (Js8Panel), the same way
    FtUnit    *pFt;
    FtPanel   *pFtPanel;
    Js8Panel  *pJs8Panel;               // JS8 (JS8Call): its own window, the same FtUnit (libjs8.dll)
    // the spots of the network on the panorama (DX cluster, POTA, SOTA, PSK Reporter: SpotNet;
    // Options -> Spots); drawn by the panorama (Panarama::setSpots), a click tunes to the spot
    SpotNet   *pSpots = nullptr;
    QTimer    *spotTimer = nullptr;
    bool       spotUiLoading = false;
    void       spotsInit();
    void       spotsToUi();
    void       spotsFromUi(bool cluster);
    void       spotsToPanorama();
    void       spotsColorButtons();
    void       onSpotClicked(double hz, QString mode, QString call);
    QString    spotsMyCall() const;
    bool       ftJs8 = false;           // the JS8 window is the one on
    static const int FT_JS8 = 64;       // ftEnter: the JS8 window
    QWidget   *ftPanel() const;         // the window on (FT or JS8)
    void       ftShowPanel();           // FTX / JS8: each its own window
    void       ftHidePanel();
    void       ftPanelStart();
    void       ftPanelStop();
    bool       ftOn;
    bool       ftTuning;            // ftTune: the locks let the tuning through
    QRect      ftSavedGeom;
    bool       ftGeomChanged;
    int        ftSavedMode, ftSavedFreq;
    QHash<int,int> ftVolSaved;          // band -> its volume before FT (set to 0 while FT)
    int ftCodecSaved = -1;              // the codec speaker volume before FT (-1: none; 0 while FT)
    bool ftTxOn = false;                // MOX keyed by the transmitter of FTX
    // the device: Micron-TRX (transceiver) / SDR-Micron (receiver, Options -> SDR)
    bool devHasTx() const;
    void applyDeviceCaps();
    void loadDeviceConfig();
    class TxLockFilter *txLock = 0;
    void ftPtt(bool on);
    void       ftSilence();             // the volumes (sound card of the band, codec) to 0 (saved)
    void       ftRestoreVolumes();      // ... back (FT off)
    void       ftView48k();             // the panorama: 48 kHz, the pivot in the middle
    QPushButton *pbFTX = 0, *pbJS8 = 0; // the bottom bar: the FT window, the JS8 window
    // CW messages (button CWM): the panel under the panorama, the Morse sender (UCP 47)
    CwSender   *pCwSnd = 0;
    CwPanel    *pCwPanel = 0;
    QWidget    *graphBox = 0;           // the panorama + the CW panel (left part of the Splitter)
    // v357: the panorama popped out into a window of its own (AetherSDR floatPanadapter /
    // dockPanadapter); its place in graphBox kept by a label meanwhile
    PanWindow  *panWindow = nullptr;
    QLabel     *panPlaceholder = nullptr;
    void panPopOut(bool out, bool remember = true);
    QPushButton *pbCWM = 0, *pbCWO = 0;
    void       cwButtonsUi();           // CWO / CWM enabled in CW only
    // CW decoder (button CWD): the panel under the panorama, the decoder thread
    CwDecoder  *pCwDec = 0;
    CwdPanel   *pCwdPanel = 0;
    QPushButton *pbCWD = 0;
    // RTTY decoder (button RTD): the panel under the panorama, the decoder thread (DeepRTTY)
    RttyDecoder *pRttyDec = 0;
    RtdPanel   *pRtdPanel = 0;
    FdvPanel   *pFdvPanel = 0;          // FreeDV: the texts received / sent (mode FDV)
    int        fdvCallSerial = 0;
    bool       fdvLastSync = false;     // the FreeDV sync of the last reading (a new reception: 0 -> 1)
    QPushButton *pbRTD = 0;
    // the remote mode (micron-server): the orange button right of Start
    QPushButton *pbRemote = 0;
    QTimer *remoteTimer = 0;
    void initRemoteButton();
    void onRemoteClicked(bool on);
    void remoteEnded();                 // Stop in the remote mode: back to the USB
    // the remote mode, a public server: a viewer shows the state the controller sets; the
    // controller sends its state (the VFO, the filter, the pitch) for the viewers
    void remoteFollow(const QString &name, const QStringList &a);
    void remoteStateOut();
    QString remoteOutVfo, remoteOutFilt, remoteOutPitch;
    int remoteOutMode = -1;
    int remoteLastAccess = -1;          // RemoteLink::access at the last tick of remoteTimer
    // the codec of the device is not used in the remote mode: the microphone / speaker boxes
    // are off and locked there, their own state comes back after it (and is what is saved)
    bool remoteCodecSaved = false, remoteCodecMic = false, remoteCodecSpk = false;
    // PureSignal (button PS of the bottom bar, see PsUnit)
    QPushButton *pbPS = 0;
    PsUnit *pPs = 0;
    bool psAttAuto = true;
    int  psTick = 0;
    QString psStyle;
    void updatePsButton();
    PsWindow *pPsWin = 0;               // the PureSignal window (made the first time it is opened)
    bool psAutoLoad = false;            // a band change loads the saved correction of the band
    void openPsWindow();
    // the WB window (wideband bandscope from RX1): made the first time it is opened; while it is
    // open RX2 (the device RX1) is off and back as it was when it closes
    WbScope *pWb = 0;
    bool wbRx2Was = false;              // RX2 was on when the window opened
    bool wbVisible = false;             // the window is open (WbScope::shown)
    void openWb(bool on);
    void wbShown(bool on);
    bool wbOpen() const;
    // frameless main window
    void setupFrameless();
    void updateMaxButton();
    void applyWindowsCaption();         // Windows: the caption styles and the frame colour
    void setupButtonStyles();           // the small helper buttons: the property small (styles/micronsdr.qss)
    void snapFreqToStep();              // once a second: VFO A / B to the grid of the step
    void setupNoiseGroup();             // BIN / NR ... WB: centred under the VFO A display
    void alignNoiseGroup();
    CentreGap *noiseGap = nullptr;
    void setupBandGroup();              // the band and filter width buttons: fixed length, at the right
    void setupSliderGroup();            // the VOL / RF / Drive / MIC sliders: fixed length, at the right
    void fixSliderLabels();             // v373: their labels as wide as their widest text (nothing moves)
    void fitSliderStack(QStackedWidget *sw);    // v373: a stacked page as wide as the page shown
    QString psBandName(int slot);       // the name of a Drive slot (the correction file)
    void psBandChanged(int slot);       // the TX band changed: reset, the saved correction
    // RTD on: the receiver in DIGU with a filter around the RTTY centre; RTD off: back
    bool       rtdManaged = false;
    int        rtdSavedMode = 0, rtdSavedBand = 0, rtdSavedDiguFilter = 0, rtdSavedL = 0, rtdSavedH = 0;
    void       rtdFilter(int centreHz, int widthHz);
    void       rtdRestore(bool restoreMode = true);
    void       rtdOff(bool restoreMode);   // RTD off by another button
    bool       rtdByCode = false;       // pbRTD changed by the program (not a click): no mode memory
    // Mode memories inside each zone (band): the frequency, the receiver's place on the panorama,
    // the zoom and its pivot - one for CW (with CWD), FDV, RTD, and one for all the other modes
    // (as before); the slot left is saved, the one entered loaded (clicks only: mode buttons,
    // CWD, RTD)
    enum { SLOT_COMMON = 0, SLOT_CW, SLOT_FDV, SLOT_RTD, SLOTS };
    struct SlotMem { int freq = 0, filt = 0; double zoom = 0.0, zpos = 0.0; };
    QHash<int, SlotMem> slotMem;        // zone * SLOTS + slot
    static int slotOfMode(int mode);
    int        slotNow() const;
    void       slotSave(int slot);
    bool       slotLoad(int slot);
    bool       rtdKeepMode = false;     // rtdOff(false): the mode left as clicked
    bool       rtdLines = false;        // RTD on: the click tuning puts a signal at its centre
    int        rtdCentre = 2210;
    std::atomic<bool> macroKey { false };   // the key of the CW messages (sender thread)
    bool       macroMox = false;        // MOX switched on for a CW macro (off after it)
    QString    cwSendBlock();           // why the CW messages may not be sent now ("": they may)
    void       ftButtonsUi();           // their state: which window is on
    int        ftExitMode = -1;         // FT ended by this mode button
    int        ftSavedFilterPos = 0;    // the receiver offset from the panorama centre before FT
    double     ftSavedZoom = 1.0, ftSavedPivot = 0.0;  // the panorama zoom before FT
    QHash<int, QPair<int, int>> ftBandSaved;   // band -> its mode, its DIGU filter before FT
    QMargins   ftSavedMargins;
    void       ftEnter(int mode);
    void       ftExit();
    void       ftTune(qint64 dial);
    void       ftLockUi(bool lock);
    void       ftModeUi(int mode);
    void       ftViewUi();                  // v416: the FTX view (the waterfall and the map) or the panorama
    bool     dspTxOpened;
    DspUnit *  dspTx() { return (dspTxOpened && pDspTx) ? pDspTx : pDsp; }
    bool     ensureDspTx();
    void     configureDspTx();
    void     txAudio(float *inL, float *inR, float *outL, float *outR, unsigned long n);
    void     monitorFilter(bool tx);
    void     applyLeveler();
    void     stepVfoBBand(int dir);    // VFO B band arrows
    MicronStatusBar *statusBar;     // bottom bar
    QLabel  *lbPwrSwr;              // output power (UCP 48)
    QLabel  *lbSwr;                 // SWR (UCP 49)
    QWidget *pwrBox;                // both, centred between the VFO B and VFO A displays
    bool     pwrSwrTx;
    int      pwrSwrP, pwrSwrS;
    void     placePwrSwr();
    void     updatePwrSwr();
    enum { TX_SPEC_BUF = 8192 };
    float    txSpecRe[TX_SPEC_BUF], txSpecIm[TX_SPEC_BUF];   // TX IQ for the TX spectrum (audio thread)
    volatile unsigned txSpecWr;
    // Own level calculations (TX peak from the TX IQ, S-meter from an FFT of the receiver IQ):
    // off, the meters of DttSP are used (they are computed there anyway). 1 = own calculation.
#define OWN_LEVEL_CALC 0
#if OWN_LEVEL_CALC
    // TX level meter: the TX IQ the device gets (audio thread writes, the meter timer reads and
    // clears): the largest |I + jQ|^2 since the last reading, dBFS = 10 log10 (1.0 = full scale)
    volatile float txMeterPeakSq;
    // S-meter: the receiver IQ (RX0 = RX1 of the program, RX1 = RX2) as its DSP gets it, for the
    // power in the filter passband (rxPassbandDbfs); dBm = dBFS + S-meter calibration
    enum { RX_SPEC_BUF = 8192 };
    float    rxSpecRe[2][RX_SPEC_BUF], rxSpecIm[2][RX_SPEC_BUF];
    volatile unsigned rxSpecWr[2];
    void     rxSpecStore(int rx, const float *left, const float *right, unsigned long n);
    double   rxPassbandDbfs(int rx, double lowHz, double highHz);
#endif
    double   smeterCal;              // dB, Options -> Calibration (S-Meter)
    bool     smeterAvg;              // S-meter: DttSP average signal strength (noise averaging)
    bool     attComp;                // S-meter: ATT / LNA compensation
    int      lnaLevel;               // S-meter: LNA gain, dB (0..30)
    float    attCompDb();            // ATT / LNA compensation, dB (S-meter, panorama scale)
    // ---- ATT / LNA state and the automatic attenuator (ATT menu -> Auto) ----
    // The LNA is its own button (its gain depends on the frequency and it adds its own noise, so
    // the automatic does not use it), kept per band like the ATT. ATT Auto moves the attenuator
    // 0..31 dB (gain g = -attenuator) - a copy of the panorama automatic: the noise floor of the
    // visible part, as the panorama automatic sees it, is moved to the target of Leveling ->
    // Auto ATT; it starts when more than the hysteresis away, then goes until within 0.5 dB.
    // Only frames made with the commanded attenuator / LNA are measured (the device reports
    // what it uses in its UCP; frames are tagged with it).
    bool     lnaOn;                  // LNA button
    int      autoSkip;               // frames to wait until the smoothed spectrum has settled
    void     setLna(bool on);
    void     setAttIndex(int index, int lna);
    enum { ATT_AUTO_INDEX = 5 };     // the "Auto" action in preampActs (0..4: -30 .. +10 dB)
    bool     attAuto;
    int      attLastManual;          // the manual index before Auto (0..4)
    int      autoGain;               // dB, -31 .. 0 (= -attenuator)
    int      cmdAtt;                 // attenuator / LNA last sent to the device
    bool     cmdLna;
    qint64   cmdMs;                  // when (monoMs)
    bool     echoTrusted;            // the device reports the attenuator / LNA it uses
    double   autoAcc;                // noise floor measurements of the current window, dB
    int      autoN;
    qint64   autoWinMs;              // start of the window (frame time)
    bool     autoMoving;
    qint64   autoHoldUntilMs;        // after TX: no measurements until then
    double   autoLastAvg;            // the floor measured before the last step down
    int      autoLastStep;
    bool     autoLowBlock;           // attenuating more does not lower the floor (receiver noise)
    double   autoLowBlockAvg;
    // S-meter: its ATT / LNA compensation switches when the samples with the new level come out
    // of the receiver DSP; meanwhile the S-meter holds its reading
    float    smComp;
    float    smCompPending;
    qint64   smCompAtMs;             // 0 = nothing pending
    int      smStateAtt;
    bool     smStateLna;
    static int gainOf(int att, bool lna, int lnaDb) { return (lna ? lnaDb : 0) - att; }
    void     attTargetOnScale();
    float    compDbFor(int att, bool lna) const { return attComp ? (float)(att - (lna ? lnaLevel : 0)) : 0.0f; }
    void     setManualAttState(int index);   // cmdAtt / cmdLna of a menu index 0..4
    void     autoAttApply(int g);
    void     autoAttStep(int g);     // ATT Auto: a step now, or (FT decoding) in the gap of the period
    void     autoAttFlush(bool apply);   // the waiting step: applied (apply) or dropped
    bool     attPending = false;     // a step of ATT Auto waits for the gap of the FT period ...
    int      attPendingG = 0;        // ... its gain (-31..0 dB)
    void     autoAttMeasure(double floorDb, float gain);
    // FT (FTX / JS8 window on): a new band (or FT just on) - for 30 s ATT Auto (and, remote, Auto
    // RF) work at once; then the level changes only in the gap of the period (ftLevelGap)
    int      ftSettleBand = -1;
    qint64   ftSettleUntilMs = 0;    // MicronTrx::monoMs
    bool     ftSettling() const;
    void     ftSettleCheck();        // each panorama frame: a new band starts the 30 s
    bool     ftLevelGap();           // a level step harmless now (not settling: the gap of the period)
    // FT remote: the decoder takes the audio of the server - its AGC held off (the fixed gain =
    // max gain + RF), RF kept on the Noise target by the decoder input level at each period
    bool     ftAgcHeld = false;
    qint64   ftLastTxMs = 0;         // the last FT transmission (on / off): its period not measured
    int      ftRfPending = 1;        // ftLevelLoop: the RF for the next gap of the period (1: none)
    void     ftAgcHold(bool on);
    static constexpr double FT_NOISE_DB = -50.0;   // FT remote: the noise of the server's audio (3000 Hz), dBFS
    void     ftLevelLoop(int decodeMs);
    // FT8 / FT4 / WSPR remote: the transmitter of the server (micron-server "FTX transmit") - the
    // server makes the waveform and keys at the time of its clock (NTP); the program sends the
    // period and the message (no audio through the network). JS8: the audio as before
    bool     ftRemoteTx() const;
    void     ftRemoteMode();         // ftx:<mode> to the server (its transmitter needs it on)
    void     ftRemoteArm();          // ftx_rxtx + ftx_tx of the transmission on
    QString  ftRemoteModeSent;
    void     attStateTick();         // the echo of the device, the S-meter compensation
    void     attButtonText();
    int      calIndexNow();          // index of CalibrateLevel[] for the current ATT state
    bool     txSpectrumShown();
    bool     makeTxSpectrum(float *db, float offsetDb);
    void     txSpectrumView(bool tx);
    int      monMode;               // MON (DUP off): the TX mode for the direct demodulation
    volatile bool monLimiter;       // MON limiter on (Options -> TX/RX)
    float    monLimEnv;             // its peak envelope
    float    monLimEnvC = 0.0f;     // the same for the codec speaker monitor
    volatile int rxMuteLeft;        // after TX: samples of the receive sound still muted
    volatile int rxRampPos, rxRampLen;  // then the fade-in
    void     rxFadeIn(float *outL, float *outR, unsigned long n);
    volatile int rxWaitLeft;        // after TX: samples the receivers may still wait for the device
    volatile int rxZeroLeft;        // TX start: zeros still to feed into the receiving DSPs
    int      rxGuardLen;            // 10 ms after the device reports receive
    int      rxLatencyLen;          // receiver pipeline + audio buffer: muted when the receivers start again
    int      rxPipeSamples(int sr); // the receiver delay (filters + AGC look-ahead), samples at sr
    volatile float dbgMicRaw, dbgMicGain, dbgTxIq;  // TX level diagnostics (peaks, log)
    volatile float txIqPeakSq;      // TX meter: peak |IQ|^2 of the TX0 samples since the last reading
    volatile int dbgTxBlocks;
    int      dbgTxTick;
    void     rxTxIdle(unsigned long n);
    void     rxIdle(unsigned long n, bool zeros);
    bool     rxWaitDevice(unsigned long n);
    bool     bandLiveBusy;          // selectBand(BAND_LIVE) tuning: no band / group switching
    float    monPrevI, monPrevQ;    // FMN: the previous sample
    float    monDc;                 // AM: the carrier level
    float    modPrevI, modPrevQ, modDc; // the same for the TX meter (AM / FM modulation)
    volatile float txModPeak;       // AM / FM: peak modulation since the last meter reading
    void     txModMeter(const float *txI, const float *txQ, unsigned long n);
    void     monitorDemod(const float *txI, const float *txQ, float *outL, float *outR, unsigned long n);
    double   txBandLow, txBandHigh;
    DspUnit *  pDsp2;             // second receiver (device RX1)
    volatile bool rx2Running;   // second receiver is heard (read by the audio callback)
    void mixRx2(float *outL, float *outR, unsigned long n);
    bool dsp2Opened;            // pDsp2->Open() done (on the first RX2 switch-on)
    bool ensureDsp2();
    void configureDsp2();
    SdrPlugin *pSdrCtrl;
    SMeterSDR  *pSmeter;
    // Frequency calibration (Options -> Calibration -> Frequency Calibration): the receiver at the
    // test frequency, a short capture of its IQ (fading), then the carrier is searched within
    // +-1 kHz (FFT, interpolated peak), its level checked, the coefficient computed
    enum { CAL_N = 32768 };             // 0.68 s at 48 kHz, bin 1.46 Hz
    std::vector<float> calRe, calIm;    // receiver IQ (receiver convention: right = I, left = Q)
    volatile int  calWr;                // audio thread writes while calCapturing
    volatile bool calCapturing;
    bool   calBusy;
    int    calTestHz;
    double calOldCoeff;
    int    calPass;                 // 1 = measurement (coefficient 1), 2 = check with the new one
    double calOffset1, calLevel1, calSnr1;
    QElapsedTimer calTimer;
    void   calStore(const float *left, const float *right, unsigned long n);
    void   calCapture();
    void   calAnalyse();
    void   calFinish(bool ok, const QString &msg);
    QSize MainWindowSize;
    QPoint MainWindowPos;
    float RxFilterHigh;
    float RxFilterLow;
    float CalibrateLevel[5];
    QByteArray splitOpt;
    float smeter2mCorr;
    float smeter07mCorr;
    QButtonGroup *pModeBut;
    QButtonGroup *pBandBut;
    QButtonGroup *pFiltBut;
    QButtonGroup *pEqBut;
    WdgGraph  	 *pGraph;
    WdgMem		 *pMem;
    // voice recorder
    VoiceRecorder *pVoiceRec;
    QMenu *pMenuPreamp;
    bool paOn;                      // external PA flag (the PA button is removed)
    QList<QAction*> preampActs;
    bool txFreqLocked() const { return TrxMode == TX; }
    // CW (CWL/CWU): the device keys (paddle / key on the device, or UCP 47 from the PC), UCP 46 = 1,
    // no TX IQ. The mode sent to the device follows the TX mode (meter timer).
    bool isCwNow();
    bool cwModeSent;
    bool cwReverse = false;         // the CW button is CWL (CW-R); normally CWU
    void setCwReverse(bool on);
    bool comKey;                    // KEY line of the secondary key / CAT key, as last reported
                                    // (the PC key, UCP 47 = comKey or macroKey or TONE; CW only)
    void onMoxClicked(bool on);     // MOX pressed / released (button, COM PTT)
    void sendKeyer();               // Options -> Keyer to the device (UCP 50..57, 59)
    bool twoToneOn;                 // 2 TONE transmitting
    int testSavedMode;              // TONE / 2 TONE: the mode before the USB switch (-1: none)
    int testSavedFocus;             // ... and the RX focus
    void testModeEnter();
    void testModeRestore();
    void syncCwMode();
    void onTwoTone(bool on);        // 2 TONE button: MOX + two-tone test signal    // no frequency change during the transmission     // ATT actions by index (0 = -30 dB .. 4 = +10 dB); the menu is mirrored
    QActionGroup *pAgPreamp;
    QMenu *pMenuAgc;
    QActionGroup *pAgAgc;
    QMenu *pMenuStep;
    QActionGroup *pAgStep;
    QMenu *pMenuFreqUpDown;
    QActionGroup *pFupDownAct;
    qreal Volume;
    qreal MonVolume;
    int glitchCoeff;
    double panRxOffset;
    double panRxScale;
    double panTxOffset;
    double panTxScale;
    QTimer *pMnFudTimer;
    QSplitter *Splitter;
    bool IsUtcTime;
    bool EqTxOn;
    bool EqRxOn;
    bool EqTxMode;
    Didgit *pDg0;
    Didgit *pDg1;
    Didgit *pDg2;
    Didgit *pDg3;
    Didgit *pDg4;
    Didgit *pDg5;
    Didgit *pDg6;
    Didgit *pDg7;
    Didgit *pDg8;
    Didgit *pDg9;
    int FreqMin;
    int FreqMax;
    void SetFreq(int Freq);
    void SetFreqMin(int Value);
    void SetFreqMax(int Value);
    void SetScaleNum(long int Num);
    int  LoadNum();
    void LoadChangeNum();
    void MnAddNewFreq(int Freq, int FilterFreq);
    int  MnMainFreq;
    bool TxMode;
    double RxFilterBandLow;
    double RxFilterBandHigh;
    void MainFreqChange(int Freq);
    double CalibrateFreq;
    // the frequency calibration: the error of the 76.8 MHz reference of the ADC, Hz <-> the coefficient
    static constexpr double CAL_REF_HZ = 76.8e6;
    static double refToCoeff(double refHz);
    static double coeffToRef(double coeff);
    int  saveVfoA;
    int  saveFilter;
    int  saveFiltId;
    int saveMode;
    int savePreamp;
    int saveWinType;
    int saveDdsFreq;
    int saveSampleRate;
    int saveVolume;
    int numBandVfoB;
    int vfoBVal[3];
    SDRMODE sdrMode;

private slots:
    void ForceStop();
    void changedVfoBUp();
    void changedVfoBDown();
    void defaultSettings();
    void defaultCalibrations();
    void onOptionsApply();
    void OnLoad();
    void OnSaveAs();
    void OnLoadCalibration();
    void OnSaveAsCalibration();
    void OnStartCalibration();
    void OnAmCarrier(int Val);
    void paramForCalibration();
    void ChangeValcoder(int val);
    void OnWheelTuneHz(int hz);
    void ChangeRxInputSignal(int index);
    void ChangeTxInputSignal(int index);
    void ChangeRxFreqSignal(int val);
    void onBreakInDelay(int val);
    void onBreakIn(int en);
    void onCatTx();
    void onCatRx();
    void SetLockMode(bool state);
    void SetLockBand(bool state);
    void SetLockFilters(bool state);
    void SetEnableFreqPanel(bool state);
    void ChangedCalibrateNum(double Num);
    void SetMemUpFreq();
    void SetMemDownFreq();
    void calibrateSCard();
    void endCalibrateCard();
    void ChangedScardUotVoltage(double val);
    void ChangeSwapLineIn(int val);
    void ChangeSwapLineOut(int val);
    void SMeterClosed();
    void onSm2mCorr(double val);
    void onSm07mCorr(double val);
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
    void OnTune();
    void onPaVacDriverChanged(int Index);
    void onCwSpeed(int speed);
    void onComPtt(bool on);          // secondary key (COM) PTT line: MOX, CW only
    void onComKey(bool on);          // secondary key (COM) KEY line, CAT key: UCP 47, CW only
    void adcMeters(int Ufwd, int Uref);
    void onXvtrxEnable(bool enable);
    void onCalibrationGen(bool status);
    void setLockIsRec(bool state);
    void setLockIsPlay(bool state);
    void setIsPause(bool state);
    void changedPlayFile(bool state);
    void setWavePath(QString path);
    void onPlayVoice(bool state);
    void onRecVoice(bool state);
    void setSunSDRState(QString ms);

    void SetUhfOsc(double MHz);
    void SetVhfOsc(double MHz);
    void OnSoundOptChanged();
    void OnShowSM(bool IsShow);
    void OnUpdateDataTime();
    void OnShowFullScreen(bool Full);
    void OnClose();
    void OnLpanel(bool Status);
    void OnMemPanel(bool Status);

    void OnTimeClick();
    void OnVacRxGain(int Val);
    void OnVacTxGain(int Val);
    void OnPbVacEn(bool Stat);
    void onChangeDigLSb(int val);
    void onChangeDigUSb(int val);
    void OnPaOn(bool Status);

    void OnAgcChanged(QAction * Action);
    void OnStepChanged(QAction * Action);
    void OnStepChanged(int val);

    void OnEqOn(bool IsOn);
    void OnEqModeChanged(int Number);
    void OnEqTxChanged(int Value);
    void OnEqRxChanged(int Value);
    void OnDspEq(bool);

    void OnSql(int Value);
    void OnGate(bool State);
    void OnGate(int Value);

    void OnCpdr(bool State);
    void OnCpdr(int Value);
    void OnPitch(int Val);
    void OnNr(bool Val);

    void OnLock(bool Val);

    void OnNb2(bool Val);
    void OnBin(bool Val);

    void OnSetPolyphase(int Status);
    void OnMox(bool Tx);
    void SetSdrTrx(bool Tx);
    void SetDspTrx(bool Tx);
    void OnMute(bool State);

    void OnMonVolume(int Val);

    void OnLineInGain(int Val);
    void OnMicInGain(int Val);
    void SetTxFilter();
    void ExControl(int Band, TRXMODE Mode);
    void onXvAntSwitch(int num);
    void OnChangeFilterFreq(int Freq);
    void LowDig0();
    void LowDig1();
    void LowDig2();
    void LowDig3();
    void LowDig4();
    void LowDig5();
    void LowDig6();
    void LowDig7();
    void LowDig8();
    void LowDig9();
    void HighDig0();
    void HighDig1();
    void HighDig2();
    void HighDig3();
    void HighDig4();
    void HighDig5();
    void HighDig6();
    void HighDig7();
    void HighDig8();
    void HighDig9();
    void OnChangeTxGainRej(double Rej);
    void OnChangeTxPhaseRej(double Rej);
    void OnChangeTxGainRejCw(double Rej);
    void OnChangeTxPhaseRejCw(double Rej);
    void OnMnNext();
    void OnMnPrev();
    void OnMenuFreqUpDownChanged(QAction* pAct);
    void OnMnFudTimeout();
    void OnChangeMainFreq(int Freq);

    void OnChangeLowFilterFreq(int FLow);
    void OnChangeHighFilterFreq(int Fhigh);
    void OnSbTxFilterChanged(int Param);
    void OnPanChangeBand(int Val);
    void OnPanChangeMode(int Val);
    void OnPanChangeFilter(int Val);
    void OnPanChangeAgc(int Val);
    void OnPanChangePreamp(int Val);
    void OnPanChangeStep(int Val);
    void OnPanChangeBin();
    void OnPanChangeNr();
    void OnPanChangeAnf();
    void OnPanChangeNb();
    void OnPanChangeNb2();
    void OnPanChangeLock();
    void OnPanChangeMemory(int val);
    void OnPanChangeSqlState();
    void OnPanChangePa();
    void OnPanChangeStation(int val);
    void OnChangeBandFilter(int value);
    void OnPanChangeMute();
    void OnPanChangeStart();
    void OnPanVolume(int Val);
    void OnPanMicGain(int Val);
    void OnPanSquelch(int Val);
    void OnPanFilterHigh(int Val);
    void OnPanFilterLow(int Val);
    void OnPanFilterWidth(int Val);
    void OnPanFilterShift(int Val);
    void OnPanDrive(int Val);
    void OnPanIF(int Val);
    void OnPanRfGain(int Val);
    void OnPanZoom(int Val);

    void OnOptChangeNrVals(int val);
    void OnOptChangeAgcVals(int val);
    void OnOptChangeNbsVals(int val);
    void OnOptChangeAnfVals(int val);
    void OnOptChangeSampleRate(int index);
    void OnOptAgcSlope(int val);
    void OnOptAgcAttak(int val);
    void OnOptAgcDecay(int val);
    void OnOptAgcHang(int val);
    void OnOptAgcHangThr(int val);
    void OnOptChangeWindow(int Window);
    void OnSplit(bool stat);
    void OnAtoB();
    void OnAfromB();
    void OnAswapB();
    void OnRx2(bool stat);
    void onDevicePtt(bool on);
    void OnFilter2Hide(bool stat);
    void OnChangeFilter2Freq(int Freq);
    void OnVfoBChanged(int Freq);
    void OnSwitchVfo(int VfoNum);
    void OnBal1();
    void OnBal2();
    void freqDbm();
    void setCalibrFreqCoeff(float val);
    void getSmeter();
    void setCalibrDbmCoeff(int num, float val);
    void resetRitValue();
    void setUpdateTime(int ms);
    void setRxEnable(bool state);
    void OnNewTune(long freq);
    void OnNewDDS(long freq);

    void OnVolume(int Val);
    void pushState();
    void popState();
    void OnOptions();
    void OnIF(int Val);
    void OnChangePreamp(int Val);
    void OnPreampChanged(QAction * Action);
    void OnChangeBand(int Mode);
    void OnChangeMainFreqWithWdgMem(int Freq, int Mode);
    void OnChangeStationFreq(int Freq);
    void OnChangeFilter(int Filter);
    void OnAgc(int Val);
    void OnChangeMode(int Mode);
    void OnModeButton(int Mode);
    void OnMic(int Val);
    void OnNb(bool Val);
    void OnAnf(bool Val);
    void OnDrive(int Val);
    void OnComp(bool State);
    void OnComp(int Value);
    void OnStart(bool Start);
    void OnSql(bool State);
    void OnAbout();

signals:
    void emitFreqDbm(int freq, float dbm);
    void emitDbm(float val);
    void TuneChanged(int Freq);
    void ModeChanged(int mode);
    void SoundCardSampleRateChanged(int rate);
};

#endif // MICRONSDR_H
