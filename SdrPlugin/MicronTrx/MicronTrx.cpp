/*
 * MicronTrx - Micron-TRX DDC/DUC transceiver over USB (FTDI FT232H, synchronous FIFO).
 * See MicronTrx.h
 */

#include "MicronTrx.h"
#include "../../HeapCheck.h"
#include "../../RemoteDsp.h"

#include <QDebug>
#include <QElapsedTimer>
#include <QMutexLocker>
#include <algorithm>
#include <cstring>
#include <cmath>

// FTDI D2XX constants
static const quint32 FT_OK                  = 0;
static const quint32 FT_OPEN_BY_DESCRIPTION = 2;
static const quint32 FT_PURGE_RX            = 1;
static const quint32 FT_PURGE_TX            = 2;
static const unsigned char FT_BITMODE_RESET  = 0x00;
static const unsigned char FT_BITMODE_SYNCFF = 0x40;

// Device and protocol
static const char          DEVICE_DESCRIPTION[] = "SDR-Micron";
static const unsigned char PREAMBLE[8] = { 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0xD5 };
static const int           RX_SAMPLES_PER_PACKET = 82;               // 24-bit IQ pairs in RX0/RX1
static const float         RX_SCALE = 1.0f / 8388608.0f;            // 24-bit full scale (2^23) -> 1.0, i.e. 0 dBFS
static const int           TX_SAMPLES_PER_PACKET = 123;              // 16-bit IQ pairs in TX0
static const int           TX_TARGET  = 1536;                        // TX ring fill before sending, samples
static const bool          TX_SWAP_IQ = false;                        // DttSP left -> device I (checked on air, duplex)
static const qint64        TX_HOLD_MAX_MS = 3000;                    // TX0 kept on after the TX at most
static const qint64        LINK_TIMEOUT_MS = 3000;                   // no data this long: connection lost
static const quint32       READ_CHUNK = 1024;                        // bytes per FT_Read (~2.2 ms of the stream)
// TX0 / CDA: the device buffers are small (2 packets now, 10 ms planned): the packets go out one
// by one after each small read, paced by the RX0 samples (the device clock). After a stall of the
// PC the backlog is not sent in one burst beyond this (the device played zeros meanwhile).
static const int           SEND_MAX_AHEAD = 3;                       // packets per stream at most at once

// Audio codec NAU8810 (protocol 2.1 SCP byte 15, 3.4 CDA, 3.5 CDC, 3.7 CDR)
static const int    CDA_SAMPLES = 123;          // 16-bit mono samples in CDA / CDC
static const int    CODEC_SCP_WAIT_MS = 100;    // SCP byte 15 = 1 -> the first register write
static const int    CODEC_GAP_MS = 20;          // between CDR packets (the device: ~15 ms each)
static const int    CODEC_VREF_MS = 200;        // VREF charged through 3 kOhm before the rest
static const int    CODEC_SPK_MS = 250;         // speaker on -> audio (datasheet 12.6: >= 250 ms)
static const int    CDA_TARGET_MIN = 1536;      // CDA ring fill before sending, samples
// NAU8810 registers (datasheet rev 2.8, chapter 13) and the values used
enum
{
    NAU_RESET = 0x00, NAU_PWR1 = 0x01, NAU_PWR2 = 0x02, NAU_PWR3 = 0x03, NAU_AIF = 0x04,
    NAU_COMPAND = 0x05, NAU_CLK1 = 0x06, NAU_CLK2 = 0x07, NAU_DAC = 0x0A, NAU_DACVOL = 0x0B,
    NAU_ADC = 0x0E, NAU_ADCVOL = 0x0F, NAU_DACLIM1 = 0x18, NAU_DACLIM2 = 0x19, NAU_ALC1 = 0x20,
    NAU_INPUT = 0x2C, NAU_PGA = 0x2D, NAU_ADCBOOST = 0x2F, NAU_OUTPUT = 0x31, NAU_SPKMIX = 0x32,
    NAU_SPKVOL = 0x36, NAU_ADCOUT = 0x3C, NAU_ALC2 = 0x21, NAU_ALC3 = 0x22, NAU_NGATE = 0x23,
    NAU_TIEOFF = 0x4F
};
static const int NAU_V_RESET     = 0x100;   // any value (D8 = 1: the address byte is not 0 = "skip")
static const int NAU_V_PWR1_FAST = 0x10F;   // DCBUFEN (1.5x speaker) | ABIASEN | IOBUFEN | REFIMP 3 kOhm
static const int NAU_V_PWR1_RUN  = 0x10D;   // the same, REFIMP 80 kOhm (normal operation)
static const int NAU_V_PWR2_MIC  = 0x015;   // BSTEN | PGAEN | ADCEN (MICBIASEN off: no bias)
static const int NAU_V_PWR3_DAC  = 0x005;   // SPKMXEN | DACEN
static const int NAU_V_PWR3_SPK  = 0x065;   // + PSPKEN | NSPKEN (BTL); MOUT off
static const int NAU_V_AIF       = 0x010;   // I2S (Philips), 16 bit, normal polarities
static const int NAU_V_CLK1      = 0x000;   // MCLK, PLL bypassed, MCLK / 1 (12.288 MHz = 256 fs), slave
static const int NAU_V_CLK2      = 0x000;   // 48 kHz filters, slow clock off
static const int NAU_V_DAC_MUTE  = 0x048;   // DACMT (soft mute) | DACOS 128x; no de-emphasis, no auto mute
static const int NAU_V_DAC_RUN   = 0x008;   // DACOS 128x
static const int NAU_V_ADC       = 0x108;   // HPFEN (audio mode, 1st order 3.7 Hz: the DC offset out) | ADCOS 128x
static const int NAU_V_VOL_0DB   = 0x0FF;   // ADC / DAC digital gain 0 dB
static const int NAU_V_DACLIM1   = 0x032;   // the DAC limiter off (default timing)
static const int NAU_V_ALC1      = 0x038;   // ALC off: the PGA gain is the register
static const int NAU_V_INPUT     = 0x003;   // MIC+ (pin 20) and MIC- to the PGA, no bias voltage
static const int NAU_V_PGA       = 0x01D;   // PGA +9.75 dB (the start gain +10 dB), not muted
static const int NAU_V_PGA_HI    = 0x02B;   // PGA +20.25 dB: "Mic Boost 10 dB"
// the microphone soft limiter: the ALC in the peak limiter mode (datasheet 12.4.2) - the PGA gain
// is never above the one set; above -6 dBFS it is reduced (attack ~1 ms), back in ~128 ms steps
static const int NAU_V_ALC_OFF   = 0x038;   // R32: ALC off (the PGA gain written while it is off)
static const int NAU_V_ALC_ON    = 0x138;   // R32: ALCEN (in the limiter mode ALCMXGAIN has no effect)
static const int NAU_V_ALC2      = 0x00F;   // R33: target (the limit) -6 dBFS
static const int NAU_V_ALC3      = 0x1A5;   // R34: ALCM limiter mode, decay 10 (128 ms), attack 5 (1 ms)
static const int NAU_V_BOOST20   = 0x100;   // PGABST: the PGA +20 dB into the boost stage (MIC+ direct off)
// the speaker in the 1.5x mode (SPKBST, bias 1.5 x VREF): VDDSPK is 5 V on Micron-TRX
static const int NAU_V_OUTPUT    = 0x006;   // SPKBST | TSEN (the tie-off automatic, as by default)
static const int NAU_V_SPKVOL    = 0x039;   // the speaker gain 0 dB: DAC full scale = output full scale
// R79: the output tie-off by hand, all tie-off switches open - with AOUTIMP the differential (BTL)
// speaker output of datasheet 12.6.3
static const int NAU_V_TIEOFF    = 0x100;
static const int NAU_V_SPKMIX    = 0x001;   // DAC -> speaker mixer only
static const int NAU_V_ADCOUT    = 0x024;   // ADCOUT driven, the ADC data in both I2S slots (LOUTR)

// Adaptive resampler
static const int    RS_TAPS    = 64;        // interpolation filter length
static const int    RS_PHASES  = 256;       // fractional positions in the table (linear between them)
static const double RS_BETA    = 10.0;      // Kaiser window; error < -90 dB up to +-0.45 Fs
static const double RS_FS      = 48000.0;
static const double RS_PI      = 3.14159265358979323846;
static const double RS_LP_TAU  = 1.0;       // s, each of two low-pass stages on the fill error
static const double RS_KP      = 0.5e-6;    // ratio change per sample of fill error (loop time constant ~40 s)
static const double RS_TI      = 120.0;     // s, integral time; damping ~0.85
static const int    RS_BURST_MAX = 4096;    // limit for the "virtual" samples since the last USB data
static const double RS_ACQ_TIME  = 15.0;    // s, clock mismatch measurement after the start
static const double RS_MAX_DEV = 2000e-6;   // +-2000 ppm
static const int    RS_DROP    = 16384;     // fill above target + this: drop the excess at once
static const int    RS_HIST    = RS_TAPS / 2 - 1;   // samples needed before the current one
static const int    RS_LB_SIZE = 65536;     // local buffer, samples

// Band scope (BS0)
static const int    BS0_DEFAULT_RATE = 3;   // 384 kHz until the panorama asks for another one
static const int    BS0_PACKETS = 13;       // PN 0..12
static const int    BS0_BYTES   = 6144;     // 2048 words x 3 bytes
static const int    BS0_PAYLOAD = 492;      // data bytes per packet (the last one: 240)
// Header byte 13 = 1: a 2048-bin frame (48 kHz when the period is shorter than 100 ms; the
// device then sends every 50 ms): 7 packets PN 0..6, 3072 bytes, the last packet 120 bytes
static const int    BS0_PACKETS_HALF = 7;
static const int    BS0_BYTES_HALF   = 3072;
static const size_t BS0_QUEUE_MAX = 16;    // frames kept for the reader (0.4 s at 25 ms)
static const bool   BS0_MIRROR  = false;    // true: reverse the bin order if the panorama is mirrored

// UCP byte offsets used here
enum
{
    UCP_RX0_FREQ   = 18,    // 18..21, Hz, big-endian
    UCP_RX0_RATE   = 39,    // 0 = 48 kHz
    UCP_RX1_FREQ   = 22,    // 22..25, Hz, big-endian
    UCP_RX1_RATE   = 40,    // 0 = 48 kHz
    UCP_BS0_FREQ   = 26,    // 26..29, Hz, band scope centre
    UCP_BS0_RATE   = 35,
    UCP_BS0_PERIOD = 41,    // 0 = 100 ms, 1 = 50 ms, 2 = 25 ms
    UCP_TX0_FREQ   = 30,    // 30..33, Hz, big-endian
    UCP_TX_LEVEL   = 37,    // 0..255
    UCP_PTT_STATE  = 42,    // RO: 1 = the device transmits (relay on)
    UCP_PTT        = 45,
    UCP_CW_MODE    = 46,
    UCP_CW_KEY     = 47,
    UCP_KEYER_SPEED   = 50,   // 10..63 WPM
    UCP_PADDLE_SWAP   = 51,   // 0 normal, 1 swapped
    UCP_KEYER_MODE    = 52,   // 0 straight key, 1 iambic A, 2 iambic B
    UCP_KEYER_WEIGHT  = 53,   // 33..66
    UCP_AUTO_SPACE    = 54,   // keyer auto letter spacing 0 / 1
    UCP_SIDETONE_LVL  = 55,   // 0..255, 0 = off
    UCP_SIDETONE_FREQ = 56,   // tens of Hz, 40..100
    UCP_CW_DEMO       = 57,   // 1 = CW without RF
    UCP_HANG_TIME     = 59,   // tens of ms, 1..100
    UCP_TX_DELAY      = 58,   // TX delay, 8..255 ms
    UCP_AUDIO_OUT     = 43,   // audio output: 0 headphones, 1 speaker
    UCP_OUT_POWER     = 48,   // RO output power: bit 7 = decimal point, bits 0..6 = 0..127 (W)
    UCP_SWR           = 49,   // RO SWR x 10, 10..99
    UCP_ATT        = 34,
    UCP_LNA        = 36,
    UCP_BPF_BYPASS = 38,
    UCP_FW_PREFIX  = 11,    // 11..14, "XXX-"
    UCP_FW_VERSION = 61     // 61..63
};

// Size of a packet by its 3-character command, 0 = unknown
static int packetSize(const unsigned char *cmd)
{
    if (!memcmp(cmd, "RX0", 3) || !memcmp(cmd, "RX1", 3) || !memcmp(cmd, "BS0", 3) || !memcmp(cmd, "TX0", 3))
        return 508;
    if (!memcmp(cmd, "UCP", 3)) return 64;
    if (!memcmp(cmd, "CDC", 3) || !memcmp(cmd, "CDA", 3)) return 262;
    if (!memcmp(cmd, "SCP", 3)) return 16;
    if (!memcmp(cmd, "CDR", 3) || !memcmp(cmd, "PIC", 3)) return 32;
    return 0;
}

// Monotonic time in microseconds (replaceable for tests)
#ifdef MTRX_SIM
extern qint64 mtrxSimNowUs;
static qint64 nowUs() { return mtrxSimNowUs; }
#else
#include <chrono>
static qint64 nowUs()
{
    return std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
#endif

// Modified Bessel function of the first kind, order 0 (Kaiser window)
static double besselI0(double x)
{
    double sum = 1.0, term = 1.0, q = x * x / 4.0;
    for (int k = 1; k < 50; k++)
    {
        term *= q / ((double)k * k);
        sum += term;
        if (term < sum * 1e-17)
            break;
    }
    return sum;
}

MicronTrx::MicronTrx(QObject *parent)
    : QThread(parent),
      ftOpenEx(0), ftClose(0), ftRead(0), ftWrite(0), ftSetBitMode(0), ftSetTimeouts(0),
      ftSetLatencyTimer(0), ftSetUSBParameters(0), ftGetQueueStatus(0), ftPurge(0), ftGetDeviceInfo(0),
      hDev(0), gotDefaults(false), rx0Freq(1800000), running(false),
      rx0Ring(65536), rx1Ring(65536), rx1On(false), rx1Mirror(false), rx1Restart(true), rx1Freq(1800000), rx1OutN(0), rx1Phase(0),
      txRing(16384), txActive(false), txHold(false), txHoldSinceMs(0), txRestart(true), txSendPrefill(true), pcPtt(false), devPtt(false),
      txFreq(7000000), txLevel(255), txCredit(0), txSn(0), txPos(0.0), txLastI(0), txLastQ(0), txErrLp(0), stTxUnderruns(0),
      lastSeq(-1), seqReset(false), streaming(false), cwMode(false), cwKey(false), adcClip(false), outPwrRaw(0), swrRaw(0), keyerSet(false), attDb(0), lnaOn(false), attSet(false), txDelayMs(25), txDelaySet(false), spkOn(false), spkSet(false),
      lbLen(0), rsPos(0), rsRatio(1.0), rsInteg(0), rsErrLp(0), rsErrLp2(0), rsTargetAdj(0), lastArrivalUs(0), totalIn(0),
      acqActive(false), acqIn0(0), acqVirt0(0), acqOut(0),
      acqN(0), acqSx(0), acqSy(0), acqSxx(0), acqSxy(0), prefilling(true),
      stRx0Packets(0), stSeqLost(0), stLostSync(0), stRingFull(0), stUnderruns(0), stDropped(0), stClip(0),
      stPpm(0), stFill(0), stTarget(0), stBs0Frames(0), stBs0Broken(0), stBs0Skipped(0), stAcqPpm(0), stAcqNew(false),
      cdaRing(16384), micRing(16384)
{
    memset(ctrl, 0, sizeof(ctrl));
    psHist.assign(PS_HIST * TX_SAMPLES_PER_PACKET * 2, 0.0f);
    for (int i = 0; i < PS_HIST; i++)
        psHistN[i] = -1;
    psRing.resize(PS_RING);
    cMic = cSpk = cBoost = cLoop = cDacR = false;
    loopDirty = dacRDirty = false;
    cVol = 50;
    cScpOn = cdcSent = false;
    codecPhase = CODEC_OFF;
    codecNextMs = 0;
    cfgDirty = boostDirty = volDirty = offReq = false;
    aMic = aSpk = false;
    codecMicFlag = false;
    codecSpkFlag = false;
    spkDataOk = false;
    cdaCredit = 0;
    cdaTarget = CDA_TARGET_MIN;
    cdaRestart = true;
    cdaPrefill = true;
    cdaSn = 0;
    cdaPos = cdaErrLp = 0.0;
    cdaLast = 0.0f;
    micLb.assign(RS_LB_SIZE / 2, 0.0f);
    micLbLen = 0;
    micPos = micErrLp = 0.0;
    micPrefill = true;
    stCdc = 0;
    stCdaUnder = 0;
    stMicUnder = 0;
    probeOnRms = probeOnNz = probeBoostRms = probeBoostNz = 0.0;
    cdrGood = -1;
    cdrFmt = 0;
    probeNoAnswer = false;
    cdcArmed = false;
    cdcZeroRun = 0;
    codecReinitMs = 0;
    reinitNoProbe = false;
    codecStateA = CODEC_ST_OFF;
    cdrFmtA = 0;
    micLevelDb = -200.0f;
    cdaPeak = 0.0f;

    // Polyphase windowed-sinc table: phase p gives the fractional delay mu = p / RS_PHASES,
    // tap k is applied to sample (current + k - RS_HIST).
    firTab.resize((RS_PHASES + 1) * RS_TAPS);
    firDiff.resize(RS_PHASES * RS_TAPS);
    for (int p = 0; p <= RS_PHASES; p++)
    {
        double mu = (double)p / RS_PHASES;
        double sum = 0;
        for (int k = 0; k < RS_TAPS; k++)
        {
            double x = (k - RS_HIST) - mu;                      // distance from the wanted point
            double sinc = (fabs(x) < 1e-12) ? 1.0 : sin(RS_PI * x) / (RS_PI * x);
            double t = (x + RS_TAPS / 2.0) / RS_TAPS * 2.0 - 1.0;   // -1..1 over the window
            double a = 1.0 - t * t;
            double w = (a > 0) ? besselI0(RS_BETA * sqrt(a)) / besselI0(RS_BETA) : 0.0;
            firTab[p * RS_TAPS + k] = (float)(sinc * w);
            sum += sinc * w;
        }
        for (int k = 0; k < RS_TAPS; k++)                       // unity gain at DC
            firTab[p * RS_TAPS + k] = (float)(firTab[p * RS_TAPS + k] / sum);
    }
    for (int p = 0; p < RS_PHASES; p++)
        for (int k = 0; k < RS_TAPS; k++)
            firDiff[p * RS_TAPS + k] = firTab[(p + 1) * RS_TAPS + k] - firTab[p * RS_TAPS + k];

    bs0Raw.assign(BS0_BYTES, 0);
    bs0Sn = -1;
    bs0Mask = 0;
    bs0Half = false;
    echoBs0Freq = 0;
    echoBs0Rate = -1;
    echoBs0Mirror = false;
    bs0MirrorReq = false;
    rx0Mirror = false;
    bs0SkipFrames = 0;
    echoAtt = -1;
    echoLna = false;
    echoAttLna = -1;
    echoAttMs = 0;
    bs0Last.db.assign(BS0_BINS, -160.0f);
    bs0Last.att = -1;
    bs0Last.lna = false;
    bs0Last.centerHz = 0;
    bs0Last.rate = -1;
    bs0Last.no = 0;
    bs0Last.timeMs = 0;
    bs0Last.half = false;
    bs0Last.mirrored = false;
    for (int r = 0; r < BS0_RATES; r++)
        bs0Cache[r] = bs0Last;
    bs0FrameNo = 0;
    bs0Freq = 1800000;
    bs0Rate = BS0_DEFAULT_RATE;
    bs0Period = 0;

    lbI.assign(RS_LB_SIZE, 0.0f);
    lbQ.assign(RS_LB_SIZE, 0.0f);
    lb1I.assign(RS_LB_SIZE, 0.0f);
    lb1Q.assign(RS_LB_SIZE, 0.0f);
    rx1OutI.assign(RS_LB_SIZE / 4, 0.0f);
    rx1OutQ.assign(RS_LB_SIZE / 4, 0.0f);
    resetResampler();
}

MicronTrx::~MicronTrx()
{
    close();
}

// ---------------------------------------------------------------------------
// FTDI library
// ---------------------------------------------------------------------------

bool MicronTrx::loadD2xx(QString *err)
{
    if (ftLib.isLoaded())
        return true;

    ftLib.setFileName("ftd2xx");        // ftd2xx.dll on Windows, libftd2xx.so on Linux
    d2xxMissing = !ftLib.load();
    if (d2xxMissing)
    {
        *err = "FTDI D2XX driver not found (ftd2xx): " + ftLib.errorString();
        return false;
    }

    ftOpenEx           = (tOpenEx)          ftLib.resolve("FT_OpenEx");
    ftClose            = (tClose)           ftLib.resolve("FT_Close");
    ftRead             = (tRead)            ftLib.resolve("FT_Read");
    ftWrite            = (tWrite)           ftLib.resolve("FT_Write");
    ftSetBitMode       = (tSetBitMode)      ftLib.resolve("FT_SetBitMode");
    ftSetTimeouts      = (tSetTimeouts)     ftLib.resolve("FT_SetTimeouts");
    ftSetLatencyTimer  = (tSetLatencyTimer) ftLib.resolve("FT_SetLatencyTimer");
    ftSetUSBParameters = (tSetUSBParameters)ftLib.resolve("FT_SetUSBParameters");
    ftGetQueueStatus   = (tGetQueueStatus)  ftLib.resolve("FT_GetQueueStatus");
    ftPurge            = (tPurge)           ftLib.resolve("FT_Purge");
    ftGetDeviceInfo    = (tGetDeviceInfo)   ftLib.resolve("FT_GetDeviceInfo");

    if (!ftOpenEx || !ftClose || !ftRead || !ftWrite || !ftSetBitMode || !ftSetTimeouts ||
        !ftSetLatencyTimer || !ftSetUSBParameters || !ftGetQueueStatus || !ftPurge || !ftGetDeviceInfo)
    {
        *err = "FTDI D2XX library is incomplete or has a wrong version";
        ftLib.unload();
        return false;
    }
    return true;
}

bool MicronTrx::usbWrite(const unsigned char *data, int len)
{
    if (remoteOn)
    {
        remoteWrite(data, len);         // the remote mode: the packets become server commands
        return true;
    }
    QMutexLocker lock(&ftMutex);
    if (!hDev)
        return false;
    quint32 written = 0;
    FT_STATUS st = ftWrite(hDev, (void *)data, (quint32)len, &written);
    if (st != FT_OK || written != (quint32)len)
    {
        qWarning() << "MicronTrx: FT_Write failed, status" << st << "written" << written << "of" << len;
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Open / close
// ---------------------------------------------------------------------------

// Open the FTDI chip and set it up (synchronous FIFO), as at the first start
bool MicronTrx::initDevice(FT_HANDLE *ph, QString *info)
{
    FT_HANDLE h = 0;
    *ph = 0;
    if (ftOpenEx((void *)DEVICE_DESCRIPTION, FT_OPEN_BY_DESCRIPTION, &h) != FT_OK || h == 0)
    {
        *info = "Micron-TRX (SDR-Micron) not found";
        return false;
    }

    // Same sequence as in the Python example
    ftSetBitMode(h, 0xFF, FT_BITMODE_RESET);
    QThread::msleep(100);
    if (ftSetBitMode(h, 0xFF, FT_BITMODE_SYNCFF) != FT_OK)
    {
        ftClose(h);
        *info = "Micron-TRX: can't set synchronous FIFO mode";
        qWarning() << "MicronTrx:" << *info;
        return false;
    }
    ftSetTimeouts(h, 100, 100);                 // read, write, ms
    ftSetLatencyTimer(h, 2);
    ftSetUSBParameters(h, 1024, 1024);          // USB transfer sizes, bytes: small, so the data come
                                                // every ~2 ms and TX0 / CDA go out evenly (no bursts)
    readChunk = (int)READ_CHUNK;
    usbXferReq = wbOn ? wbUsb.load() : 0;       // the WB window runs: its size again
    QThread::msleep(1500);                      // device initialisation
    ftPurge(h, FT_PURGE_RX | FT_PURGE_TX);

    quint32 type = 0, id = 0;
    char serial[16] = { 0 };
    char descr[64] = { 0 };
    ftGetDeviceInfo(h, &type, &id, serial, descr, 0);
    devInfo = QString("%1   S/N %2").arg(QString::fromLatin1(descr)).arg(QString::fromLatin1(serial));
    *ph = h;
    return true;
}

bool MicronTrx::open(QString *info)
{
    if (remoteReq)
        return openRemote(info);
    if (hDev)
    {
        // Resume after pause(): the audio callback is not running now,
        // so the ring can be emptied from this thread.
        rx0Ring.skip(rx0Ring.available());
        resetResampler();
        rx1Restart = true;
        seqReset = true;
        streaming = true;
        {
            QMutexLocker lock(&codecMutex);
            cdcSent = false;            // byte 15 = 1 in the SCP below: the codec set up again
            codecApplyRequest();        // the choice of the options, as it is now
        }
        sendScp(true);
        sendUcp();
        *info = devInfo;
        qDebug() << "MicronTrx: resumed";
        return true;
    }

    QString err;
    if (!loadD2xx(&err))
    {
        *info = err;
        qWarning() << "MicronTrx:" << err;
        return false;
    }

    // the reader thread may still be running (trying to reconnect): stop it, open here
    if (isRunning())
    {
        running = false;
        wait(5000);
    }

    FT_HANDLE h = 0;
    if (!initDevice(&h, info))
    {
        qWarning() << "MicronTrx:" << *info;
        return false;
    }

    // Reset the state. The reader and the audio callback are not running now.
    inBuf.clear();
    inBuf.reserve(4 * READ_CHUNK);
    {
        QMutexLocker lock(&ctrlMutex);
        gotDefaults = false;
    }
    rx0Ring.reset();
    adcClip = false;
    openAtMs = monoMs();                // v384: the CLIP timeline of the start (the log)
    clipFirstMs = -1;
    clipLastMs = -1;
    clipLogged = false;
    tx0AtMs = openAtMs + 1500;          // v384: TX0 later (see sendScp)
    tx0On = false;
    rx1Restart = true;
    resetResampler();           // keeps the clock mismatch estimate from the previous run
    lastSeq = -1;
    stRx0Packets = 0; stSeqLost = 0; stLostSync = 0; stRingFull = 0;
    stUnderruns = 0; stDropped = 0; stClip = 0;

    {
        QMutexLocker lock(&codecMutex);
        cdcSent = false;                // SCP byte 15 = 1 below starts the codec set-up
        codecApplyRequest();
        codecPhase = CODEC_OFF;
        codecSteps.clear();
        spkDataOk = false;
    }
    {
        QMutexLocker lock(&ftMutex);
        hDev = h;
    }
    running = true;
    start(QThread::TimeCriticalPriority);

    // Enable RX0. The device answers with RX0 packets, each followed by a UCP;
    // the first UCP gives us the device defaults, then our settings are sent (see onUcp).
    streaming = true;
    sendScp(true);

    *info = devInfo;
    qDebug() << "MicronTrx: opened" << devInfo;
    return true;
}

bool MicronTrx::sendPacket(const QByteArray &p)
{
    if (!hDev || p.isEmpty())
        return false;
    return usbWrite((const unsigned char *)p.constData(), p.size());
}

void MicronTrx::pause()
{
    if (remoteOn)
    {
        closeRemote();                  // remote: the connection ends (the next Start connects again)
        return;
    }
    streaming = false;              // no data expected: the watchdog waits
    if (!hDev)
        return;
    codecPowerDownNow();
    sendScp(false);
    qDebug() << "MicronTrx: paused";
}

void MicronTrx::close()
{
    if (remoteOn)
    {
        closeRemote();
        return;
    }
    streaming = false;
    if (hDev)
    {
        codecPowerDownNow();
        sendScp(false);             // stop all streams
    }
    running = false;
    wait(5000);                     // reader exits after one read timeout (or a reconnect attempt)
    if (!hDev)
        return;

    QMutexLocker lock(&ftMutex);
    ftSetBitMode(hDev, 0xFF, FT_BITMODE_RESET);
    QThread::msleep(100);
    ftClose(hDev);
    hDev = 0;
    qDebug() << "MicronTrx: closed";
}

// ---------------------------------------------------------------------------
// Control packets
// ---------------------------------------------------------------------------

void MicronTrx::sendScp(bool rx0)
{
    if (model == RX)
    {
        // SDR-Micron: RX0 on / off, its band scope off (the panorama frames are made from RX0)
        sendRxCtrl(rx0);
        unsigned char bs[32];
        memset(bs, 0, sizeof(bs));
        memcpy(bs, PREAMBLE, 8);
        memcpy(bs + 8, "BS0", 3);
        bs[11] = 0;                     // disabled
        bs[12] = 100;                   // period, ms
        usbWrite(bs, sizeof(bs));
        tx0On = true;                   // v384: no TX0 here (run does not wait for it)
        return;
    }
    unsigned char pkt[16];
    memset(pkt, 0, sizeof(pkt));
    memcpy(pkt, PREAMBLE, 8);
    memcpy(pkt + 8, "SCP", 3);
    pkt[11] = rx0 ? 1 : 0;          // RX0 enable
    pkt[12] = (rx0 && (rx1On || wbOn)) ? 1 : 0;   // RX1 enable (second receiver or the WB window)
    pkt[13] = rx0 ? 1 : 0;          // BS0 enable (band scope for the panorama)
    // TX0 enable: always (the program uses TX0); the samples go only while transmitting (sendTx0).
    // v384: not in the first 1.5 s after the open (AetherSDR's MicronSDR branch enables RX0 and BS0
    // only): the reader enables it then (run), a transmission at once
    pkt[14] = (rx0 && (txActive || monoMs() >= tx0AtMs.load())) ? 1 : 0;
    tx0On = pkt[14] != 0;
    // 15 CDC: the audio codec (microphone and / or speaker on). 0 -> 1: the registers are written
    // CODEC_SCP_WAIT_MS later (codecTick)
    bool cdc;
    {
        QMutexLocker lock(&codecMutex);
        cdc = rx0 && cScpOn;
        if (cdc && !cdcSent)
        {
            codecPhase = CODEC_START;
            codecNextMs = monoMs() + CODEC_SCP_WAIT_MS;
            codecSteps.clear();
            offReq = false;
            spkDataOk = false;
            codecStateA = CODEC_ST_CHECK;
            reinitNoProbe = false;          // a new SCP start: the self-test again
        }
        else if (!cdc && cdcSent)
        {
            codecPhase = CODEC_OFF;
            codecSteps.clear();
            spkDataOk = false;
            codecStateA = CODEC_ST_OFF;
            micLevelDb = -200.0f;
        }
        cdcSent = cdc;
        codecMicFlag = cdc && cMic;
        codecSpkFlag = cdc && cSpk;
    }
    pkt[15] = cdc ? 1 : 0;
    qDebug() << "MicronTrx: SCP RX0" << pkt[11] << "RX1" << pkt[12] << "BS0" << pkt[13] << "TX0" << pkt[14] << "CDC" << pkt[15];
    usbWrite(pkt, sizeof(pkt));
}

// SDR-Micron (receiver): Preamble + 'RX0' + enable + rate + 4 bytes frequency (MSB first) +
// attenuation + 14 zeros; 192 kHz (rate 2). The device does not answer: the attenuator it uses is
// the one sent (the echo for the panorama / S-meter compensation is set here)
void MicronTrx::sendRxCtrl(bool enable)
{
    unsigned char pkt[32];
    memset(pkt, 0, sizeof(pkt));
    memcpy(pkt, PREAMBLE, 8);
    memcpy(pkt + 8, "RX0", 3);
    int att;
    {
        QMutexLocker lock(&ctrlMutex);
        const quint32 f = (quint32)rx0Freq;
        pkt[11] = enable ? 1 : 0;
        pkt[12] = RXM_RATE_CODE;        // 192 kHz: the panorama 192 kHz wide, the receiver audio decimated to 48 kHz
        pkt[13] = (f >> 24) & 0xFF;
        pkt[14] = (f >> 16) & 0xFF;
        pkt[15] = (f >>  8) & 0xFF;
        pkt[16] =  f        & 0xFF;
        att = attSet ? qBound(0, attDb, 31) : 0;
        pkt[17] = (unsigned char)att;
    }
    if (echoAttLna.load() != att)
    {
        qDebug() << "MicronTrx: SDR-Micron attenuator" << att << "dB";
        echoAttLna = att;               // no LNA in the receiver
        echoAttMs = monoMs();
        echoAtt = att;
        echoLna = false;
    }
    usbWrite(pkt, sizeof(pkt));
}

void MicronTrx::sendUcp()
{
    if (model == RX)
    {
        sendRxCtrl(streaming.load());
        return;
    }
    unsigned char pkt[64];
    {
        QMutexLocker lock(&ctrlMutex);
        if (!gotDefaults)
            return;                 // will be sent when the first UCP arrives

        // PureSignal while transmitting: RX0 on the TX frequency (the feedback of the own signal)
        psOverride = psArm.load();
        quint32 f = (quint32)(psOverride ? txFreq : rx0Freq);
        ctrl[UCP_RX0_FREQ + 0] = (f >> 24) & 0xFF;
        ctrl[UCP_RX0_FREQ + 1] = (f >> 16) & 0xFF;
        ctrl[UCP_RX0_FREQ + 2] = (f >>  8) & 0xFF;
        ctrl[UCP_RX0_FREQ + 3] =  f        & 0xFF;
        ctrl[UCP_RX0_RATE] = 0;     // 48 kHz
        // RX1: the second receiver (48 kHz) or the part of the WB window being captured
        const bool wb = wbOn.load();
        quint32 f1 = (quint32)(wb ? wbFreq : rx1Freq);
        ctrl[UCP_RX1_FREQ + 0] = (f1 >> 24) & 0xFF;
        ctrl[UCP_RX1_FREQ + 1] = (f1 >> 16) & 0xFF;
        ctrl[UCP_RX1_FREQ + 2] = (f1 >>  8) & 0xFF;
        ctrl[UCP_RX1_FREQ + 3] =  f1        & 0xFF;
        ctrl[UCP_RX1_RATE] = wb ? (unsigned char)wbRate : 0;     // 0 = 48 kHz
        if (bpfSet)
            ctrl[UCP_BPF_BYPASS] = bpfBypass ? 1 : 0;
        quint32 fb = (quint32)bs0Freq;
        ctrl[UCP_BS0_FREQ + 0] = (fb >> 24) & 0xFF;
        ctrl[UCP_BS0_FREQ + 1] = (fb >> 16) & 0xFF;
        ctrl[UCP_BS0_FREQ + 2] = (fb >>  8) & 0xFF;
        ctrl[UCP_BS0_FREQ + 3] =  fb        & 0xFF;
        ctrl[UCP_BS0_RATE] = (unsigned char)bs0Rate;
        ctrl[UCP_BS0_PERIOD] = (unsigned char)bs0Period;
        quint32 ft = (quint32)txFreq;
        ctrl[UCP_TX0_FREQ + 0] = (ft >> 24) & 0xFF;
        ctrl[UCP_TX0_FREQ + 1] = (ft >> 16) & 0xFF;
        ctrl[UCP_TX0_FREQ + 2] = (ft >>  8) & 0xFF;
        ctrl[UCP_TX0_FREQ + 3] =  ft        & 0xFF;
        ctrl[UCP_TX_LEVEL] = (unsigned char)txLevel;
        ctrl[UCP_PTT]      = pcPtt ? 1 : 0;     // PTT from the PC (only when the PC started the TX)
        ctrl[UCP_CW_MODE]  = cwMode ? 1 : 0;    // 1: CW, keyed by the device; 0: SSB/AM/FM/DIG from TX0
        ctrl[UCP_CW_KEY]   = (cwMode && cwKey) ? 1 : 0;
        if (txDelaySet)
            ctrl[UCP_TX_DELAY] = (unsigned char)qBound(8, txDelayMs, 255);
        if (spkSet)
            ctrl[UCP_AUDIO_OUT] = spkOn ? 1 : 0;
        if (psOverride)
        {
            ctrl[UCP_ATT] = (unsigned char)qBound(0, psAtt.load(), 31);   // the PS attenuator
            ctrl[UCP_LNA] = 0;
        }
        else if (attSet)
        {
            ctrl[UCP_ATT] = (unsigned char)qBound(0, attDb, 31);
            ctrl[UCP_LNA] = lnaOn ? 1 : 0;
        }
        if (keyerSet)
        {
            ctrl[UCP_KEYER_SPEED]   = (unsigned char)qBound(10, keyer.speed, 63);
            ctrl[UCP_PADDLE_SWAP]   = keyer.paddleSwap ? 1 : 0;
            ctrl[UCP_KEYER_MODE]    = (unsigned char)qBound(0, keyer.mode, 2);
            ctrl[UCP_KEYER_WEIGHT]  = (unsigned char)qBound(33, keyer.weight, 66);
            ctrl[UCP_AUTO_SPACE]    = keyer.autoSpace ? 1 : 0;
            ctrl[UCP_SIDETONE_LVL]  = (unsigned char)qBound(0, keyer.sideToneLevel, 255);
            ctrl[UCP_SIDETONE_FREQ] = (unsigned char)qBound(40, keyer.sideToneFreq10, 100);
            ctrl[UCP_CW_DEMO]       = keyer.cwDemo ? 1 : 0;
            ctrl[UCP_HANG_TIME]     = (unsigned char)qBound(1, keyer.hangTime10, 100);
        }
        memcpy(pkt, ctrl, sizeof(pkt));
    }
    usbWrite(pkt, sizeof(pkt));
}

// Negative frequencies: a real ADC signal has the mirror image at -f, so the device is tuned
// to |f| and the result mirrored: RX0 with Q negated (conjugate), BS0 with the bins reversed.
void MicronTrx::setFrequencies(qint64 rx0Hz, qint64 bs0Hz)
{
    if (qAbs(rx0Hz) > 0xFFFFFFFFLL || qAbs(bs0Hz) > 0xFFFFFFFFLL)
        return;
    {
        QMutexLocker lock(&ctrlMutex);
        rx0Freq = qAbs(rx0Hz);
        rx0Mirror = rx0Hz < 0;
        bs0Freq = qAbs(bs0Hz);
        bs0MirrorReq = bs0Hz < 0;
    }
    if (hDev)
        sendUcp();
}

void MicronTrx::setBs0(qint64 centerHz, int rate)
{
    if (qAbs(centerHz) > 0xFFFFFFFFLL || rate < 0 || rate >= BS0_RATES)
        return;
    {
        QMutexLocker lock(&ctrlMutex);
        if (bs0Freq == qAbs(centerHz) && bs0MirrorReq == (centerHz < 0) && bs0Rate == rate)
            return;
        bs0Freq = qAbs(centerHz);
        bs0MirrorReq = centerHz < 0;
        bs0Rate = rate;
    }
    if (hDev)
        sendUcp();
}

void MicronTrx::setBs0Period(int code)
{
    if (code < 0 || code > 2)
        return;
    {
        QMutexLocker lock(&ctrlMutex);
        if (bs0Period == code)
            return;
        bs0Period = code;
    }
    if (hDev)
        sendUcp();
}

int MicronTrx::bs0SpanHz(int rate)
{
    return 48000 << rate;
}

bool MicronTrx::getBs0Frame(Bs0Frame *dst, quint32 *lastNo)
{
    QMutexLocker lock(&bs0Mutex);
    if (bs0Queue.empty())
        return false;
    if (bs0Queue.front().dueMs > 0 && bs0Queue.front().dueMs > monoMs())
        return false;                   // the remote mode: an interpolated frame not due yet
    std::swap(*dst, bs0Queue.front());
    bs0Queue.pop_front();
    *lastNo = dst->no;
    return true;
}

bool MicronTrx::getCachedBs0Frame(int rate, Bs0Frame *dst)
{
    if (rate < 0 || rate >= BS0_RATES)
        return false;
    QMutexLocker lock(&bs0Mutex);
    if (bs0Cache[rate].no == 0)
        return false;
    *dst = bs0Cache[rate];
    return true;
}

void MicronTrx::setRx0Freq(qint64 hz)
{
    if (qAbs(hz) > 0xFFFFFFFFLL)
        return;
    {
        QMutexLocker lock(&ctrlMutex);
        rx0Freq = qAbs(hz);
        rx0Mirror = hz < 0;
    }
    if (hDev)
        sendUcp();
}

// ---------------------------------------------------------------------------
// Reader thread
// ---------------------------------------------------------------------------

// No data from the device for LINK_TIMEOUT_MS (USB unplugged, power off, ...): close the handle;
// the program goes back to the starting point (stopped) and waits for the Start button, which
// opens the device as at the first start.
void MicronTrx::linkLost()
{
    qWarning() << "MicronTrx: no data from the device for" << LINK_TIMEOUT_MS << "ms - connection lost";
    {
        QMutexLocker lock(&ftMutex);
        if (hDev)
            ftClose(hDev);          // may fail when the device is gone: the handle is dropped anyway
        hDev = 0;
    }
    txHold = false;
    adcClip = false;
    {
        QMutexLocker lock(&codecMutex);
        cdcSent = false;
        codecPhase = CODEC_OFF;
        codecSteps.clear();
        spkDataOk = false;
        codecMicFlag = false;
        codecSpkFlag = false;
    }
    if (devPtt)
    {
        devPtt = false;
        emit devicePttChanged(false);
    }
    running = false;
    emit linkState(false, "Micron-TRX: connection lost - press Start");
}

void MicronTrx::run()
{
    std::vector<unsigned char> chunk(65536);    // up to the largest read size (setUsbTransfer)
    QElapsedTimer statTimer;
    statTimer.start();

    QElapsedTimer linkTimer;            // since the last data from the device
    linkTimer.start();

    while (running && hDev)
    {

        // A new USB request / read size (RX1 for the WB window), set here, on the thread that reads
        const int xfer = usbXferReq.exchange(0);
        if (xfer > 0)
        {
            {
                QMutexLocker lock(&ftMutex);
                ftSetUSBParameters(hDev, (quint32)xfer, 1024);
            }
            readChunk = xfer;
            qDebug() << "MicronTrx: USB transfer / read size" << xfer << "bytes";
        }
        // Blocking read: returns when readChunk bytes (READ_CHUNK, the WB window: more) are
        // received or after the read timeout.
        quint32 got = 0;
        FT_STATUS st = ftRead(hDev, chunk.data(), (quint32)readChunk.load(), &got);
        if (st != FT_OK)
        {
            qWarning() << "MicronTrx: FT_Read failed, status" << st;
            QThread::msleep(100);
        }
        else if (got)
        {
            inBuf.insert(inBuf.end(), chunk.begin(), chunk.begin() + got);
            parse();
            {
                const qint64 t = nowUs(), prev = lastArrivalUs.load();
                if (prev > 0 && t - prev > stMaxGapUs.load())
                    stMaxGapUs = t - prev;      // the longest pause between two reads (the log)
                lastArrivalUs = t;
            }
            sendTx0();
            sendCda();
            linkTimer.restart();
        }
        codecTick();
        // v384: TX0 enabled once its delay after the open is over
        if (streaming && !tx0On.load() && monoMs() >= tx0AtMs.load())
            sendScp(true);
        if (!streaming)
            linkTimer.restart();        // paused: no data expected
        else if (linkTimer.elapsed() >= LINK_TIMEOUT_MS)
        {
            linkLost();                 // the handle is closed, the reader ends here
            break;
        }

        if (stAcqNew.exchange(false))
            qDebug() << "MicronTrx: clock mismatch measured" << qRound(stAcqPpm.load() * 100) / 100.0 << "ppm";

        if (statTimer.elapsed() >= 5000)
        {
            statTimer.restart();
            qDebug().noquote() << "MicronTrx: reads: longest pause" << QString::number(stMaxGapUs.exchange(0) / 1000.0, 'f', 1)
                               << "ms | TX0 burst max" << stTxBurst.exchange(0) << "dropped" << stTxDropPk.exchange(0);
            // v384: when the CLIP of the start was seen, once a session
            if (!clipLogged && clipFirstMs.load() >= 0)
            {
                clipLogged = true;
                qDebug() << "MicronTrx: CLIP after the open: first" << clipFirstMs.load() << "ms, last"
                         << clipLastMs.load() << "ms (TX0 enabled" << tx0AtMs.load() - openAtMs << "ms after the open)";
            }
            qDebug() << "MicronTrx: RX0 pkts" << stRx0Packets.exchange(0)
                     << "seq lost" << stSeqLost.exchange(0)
                     << "resync" << stLostSync.exchange(0)
                     << "ring full" << stRingFull.exchange(0)
                     << "underruns" << stUnderruns.exchange(0)
                     << "dropped" << stDropped.exchange(0)
                     << "clip" << stClip.exchange(0)
                     << "| BS0 frames" << stBs0Frames.exchange(0) << "broken" << stBs0Broken.exchange(0)
                     << "skipped" << stBs0Skipped.exchange(0)
                     << "| fill" << stFill.load() << "target" << stTarget.load()
                     << "ppm" << qRound(stPpm.load() * 100) / 100.0;
            if (cdcSent)
            {
                const double rms = cdcLog.n > 0 ? sqrt(cdcLog.sumsq / cdcLog.n) : 0.0;
                const float cp = cdaPeak.exchange(0.0f);
                qDebug().noquote().nospace() << "MicronTrx: codec phase " << codecPhase << ", CDC pkts " << stCdc.exchange(0)
                         << ", CDC data: rms " << QString::number(20.0 * log10(qMax(rms, 1e-3) / 32768.0), 'f', 1)
                         << " dBFS, peak " << QString::number(20.0 * log10(qMax(cdcLog.peak, 1e-3) / 32768.0), 'f', 1)
                         << " dBFS, non-zero " << QString::number(100.0 * cdcLog.nzFrac(), 'f', 1) << " %"
                         << " | mic ring " << micRing.available() << ", underruns " << stMicUnder.exchange(0)
                         << " | CDA ring " << cdaRing.available() << ", underruns " << stCdaUnder.exchange(0)
                         << ", peak sent " << QString::number(20.0 * log10(qMax(cp, 1e-6f)), 'f', 1) << " dBFS"
                         << ", CDR format " << cdrFmt
                         << " | device: CDA lost " << devUcp15.load() << ", buff error " << devUcp16.load()
                         << ", parse errors " << devUcp17.load()
                         << " | CDA burst max " << stCdaBurst.exchange(0) << ", dropped " << stCdaDropPk.exchange(0);
                cdcLog.reset();
            }
        }
    }
}

void MicronTrx::parse()
{
    size_t pos = 0;
    const size_t n = inBuf.size();

    while (n - pos >= 11)
    {
        const unsigned char *p = &inBuf[pos];

        if (memcmp(p, PREAMBLE, 8) != 0)
        {
            // Lost sync: look for the next preamble
            stLostSync++;
            std::vector<unsigned char>::iterator it =
                std::search(inBuf.begin() + pos + 1, inBuf.end(), PREAMBLE, PREAMBLE + 8);
            if (it == inBuf.end())
                pos = n - 7;        // keep a possible partial preamble
            else
                pos = it - inBuf.begin();
            continue;
        }

        int size = packetSize(p + 8);
        if (size == 0)
        {
            stLostSync++;
            pos += 8;               // unknown command, skip the preamble and resync
            continue;
        }
        if (n - pos < (size_t)size)
            break;                  // wait for the rest of the packet

        if (!memcmp(p + 8, "RX0", 3))
            onRx0(p);
        else if (!memcmp(p + 8, "UCP", 3))
            onUcp(p);
        else if (!memcmp(p + 8, "BS0", 3))
            onBs0(p);
        else if (!memcmp(p + 8, "RX1", 3))
            onRx1(p);
        else if (!memcmp(p + 8, "CDC", 3))
            onCdc(p);

        pos += size;
    }

    inBuf.erase(inBuf.begin(), inBuf.begin() + pos);
}

void MicronTrx::onRx0(const unsigned char *p)
{
    if (model == RX)
    {
        // SDR-Micron: FW1 FW2 CLIP, no sequence number, no PureSignal stamp
        adcClip = (p[13] != 0);
        if (p[13])
            stClip++;
        stRx0Packets++;
        if (rxFw.isEmpty() && p[11] >= '0' && p[11] <= '9')
        {
            rxFw = QString("%1.%2").arg(QChar(p[11])).arg(QChar(p[12]));
            qDebug().noquote() << "MicronTrx: SDR-Micron firmware" << rxFw;
        }
        // 82 pairs at 192 kHz, I + jQ as they come: the panorama takes them all (so it is not
        // mirrored), the receiver (DttSP, 48 kHz) every 4th after a low pass, I and Q swapped
        float iq[2 * RX_SAMPLES_PER_PACKET];
        const unsigned char *d = p + 16;
        for (int k = 0; k < RX_SAMPLES_PER_PACKET; k++, d += 6)
        {
            qint32 i = (qint32)(((quint32)d[0] << 24) | ((quint32)d[1] << 16) | ((quint32)d[2] << 8)) >> 8;
            qint32 q = (qint32)(((quint32)d[3] << 24) | ((quint32)d[4] << 16) | ((quint32)d[5] << 8)) >> 8;
            iq[2 * k] = i * RX_SCALE;
            iq[2 * k + 1] = q * RX_SCALE;
        }
        rxModelSamples(iq, RX_SAMPLES_PER_PACKET, rx0Mirror.load());
        float out[2 * RX_SAMPLES_PER_PACKET];
        const int nOut = rxModelDecimate(iq, RX_SAMPLES_PER_PACKET, out);
        totalIn += nOut;
        if (rx0Ring.freeSpace() < (unsigned)nOut)
        {
            stRingFull++;
            return;
        }
        // the receiver (DttSP) wants I and Q swapped, as for the TRX (else the other sideband); the
        // panorama above takes them as they are
        for (int k = 0; k < nOut; k++)
            rx0Ring.push(out[2 * k + 1], out[2 * k]);
        return;
    }
    int seq = p[11];
    if (seqReset.exchange(false))
        lastSeq = -1;
    if (lastSeq >= 0 && seq != ((lastSeq + 1) & 0xFF))
        stSeqLost++;
    lastSeq = seq;
    adcClip = (p[12] != 0);         // CLIP as it is (the FPGA makes its timing): shown on the panorama
    if (p[12])
    {
        stClip++;
        const qint64 t = monoMs() - openAtMs;   // v384: the timeline of the start (the log)
        if (clipFirstMs.load() < 0)
            clipFirstMs = t;
        clipLastMs = t;
    }
    stRx0Packets++;
    psOnRx0(p);                         // PureSignal: the stamp (bytes 13 .. 15)
    if (txActive || txHold)
        txCredit += RX_SAMPLES_PER_PACKET;  // the TX0 stream is paced by the RX0 samples (one clock)
    if (codecSpkFlag)
        cdaCredit += RX_SAMPLES_PER_PACKET; // the CDA stream too (the codec runs on the same clock)
    totalIn += RX_SAMPLES_PER_PACKET;   // counted even if the ring is full: used to measure the rate

    if (rx0Ring.freeSpace() < (unsigned)RX_SAMPLES_PER_PACKET)
    {
        stRingFull++;               // audio side is not reading (stopped or too slow)
        return;
    }

    // 82 pairs: I2 I1 I0 Q2 Q1 Q0, 24-bit two's complement, MSB first
    const unsigned char *d = p + 16;
    for (int k = 0; k < RX_SAMPLES_PER_PACKET; k++, d += 6)
    {
        qint32 i = (qint32)(((quint32)d[0] << 24) | ((quint32)d[1] << 16) | ((quint32)d[2] << 8)) >> 8;
        qint32 q = (qint32)(((quint32)d[3] << 24) | ((quint32)d[4] << 16) | ((quint32)d[5] << 8)) >> 8;
        // DttSP expects I in the left channel and Q in the right one; for Micron-TRX
        // they are swapped, otherwise the spectrum is mirrored.
        rx0Ring.push(q * RX_SCALE, i * RX_SCALE);
    }
}

// BS0: one frame = 13 packets with the same SN, PN 0..12; 4096 12-bit log bins (protocol 3.2)
void MicronTrx::onBs0(const unsigned char *p)
{
    int sn = p[11];
    int pn = p[12];
    bool half = (p[13] == 1);
    const int packets = half ? BS0_PACKETS_HALF : BS0_PACKETS;
    const int bytes = half ? BS0_BYTES_HALF : BS0_BYTES;
    if (pn >= packets)
        return;

    if (sn != bs0Sn || half != bs0Half)
    {
        if (bs0Mask != 0)
            stBs0Broken++;              // previous frame did not complete
        bs0Sn = sn;
        bs0Half = half;
        bs0Mask = 0;
    }
    int offset = pn * BS0_PAYLOAD;
    int len = bytes - offset;
    if (len > BS0_PAYLOAD)
        len = BS0_PAYLOAD;
    memcpy(&bs0Raw[offset], p + 16, len);
    bs0Mask |= 1u << pn;

    if (bs0Mask != (1u << packets) - 1)
        return;
    bs0Mask = 0;

    // Settings of this frame are not known for sure: right after a change, or before the
    // first UCP from the device
    if (echoBs0Rate < 0 || bs0SkipFrames > 0)
    {
        if (bs0SkipFrames > 0)
            bs0SkipFrames--;
        stBs0Skipped++;
        return;
    }

    // Complete frame: unpack W2 W1 W0 -> two bins. FPGA scale (noise floor at the same place
    // at every rate): value = bin / 24 + 6 - 171.3; true dBFS = value + 3 * rate.
    const float offsetDb = 6.0f - 171.3f;
    QMutexLocker lock(&bs0Mutex);
    std::vector<float> &bs0Frame = bs0Last.db;
    const unsigned char *w = bs0Raw.data();
    if (!half)
    {
        for (int a = 0; a < BS0_BINS / 2; a++, w += 3)
        {
            int b0 = (w[0] << 4) | (w[1] >> 4);
            int b1 = ((w[1] & 0x0F) << 8) | w[2];
            int k = BS0_MIRROR ? BS0_BINS - 1 - 2 * a : 2 * a;
            int k1 = BS0_MIRROR ? k - 1 : k + 1;
            bs0Frame[k]  = b0 / 24.0f + offsetDb;
            bs0Frame[k1] = b1 / 24.0f + offsetDb;
        }
    }
    else
    {
        // 2048 bins (1024 words): every bin into two adjacent 4096-bins (exact power, the
        // noise statistics stay as they are); the frame is then half a 4096-bin to the right,
        // the reader corrects the centre (Bs0Frame::half)
        for (int a = 0; a < BS0_BINS / 4; a++, w += 3)
        {
            int b0 = (w[0] << 4) | (w[1] >> 4);
            int b1 = ((w[1] & 0x0F) << 8) | w[2];
            float v0 = b0 / 24.0f + offsetDb;
            float v1 = b1 / 24.0f + offsetDb;
            int j0 = 2 * a, j1 = 2 * a + 1;                 // 2048-bin numbers
            if (BS0_MIRROR)
            {
                j0 = BS0_BINS / 2 - 1 - j0;
                j1 = BS0_BINS / 2 - 1 - j1;
            }
            bs0Frame[2 * j0] = bs0Frame[2 * j0 + 1] = v0;
            bs0Frame[2 * j1] = bs0Frame[2 * j1 + 1] = v1;
        }
    }
    if (echoBs0Mirror)
        std::reverse(bs0Frame.begin(), bs0Frame.end());   // spectrum at -f = spectrum at +f
    bs0Last.mirrored = echoBs0Mirror;
    bs0Last.centerHz = echoBs0Mirror ? -echoBs0Freq : echoBs0Freq;
    bs0Last.rate = echoBs0Rate;
    bs0Last.att = echoAtt;
    bs0Last.lna = echoLna;
    bs0Last.no = ++bs0FrameNo;
    if (bs0Last.no == 0)                        // 0 means "no frame"
        bs0Last.no = ++bs0FrameNo;
    bs0Last.timeMs = monoMs();
    bs0Last.half = half;
    bs0Cache[bs0Last.rate] = bs0Last;
    bs0Queue.push_back(bs0Last);
    while (bs0Queue.size() > BS0_QUEUE_MAX)
        bs0Queue.pop_front();
    stBs0Frames++;
    HEAP_CHECK("MicronTrx BS0 frame", 50);
}

void MicronTrx::onUcp(const unsigned char *p)
{
    HEAP_CHECK("MicronTrx UCP", 100);
    // the device counters of the speaker stream (read only, each mod 256): 15 CDA packets lost
    // (by SN), 16 speaker buffer errors (overflows + underruns), 17 stream parse errors
    devUcp15 = p[15];
    devUcp16 = p[16];
    devUcp17 = p[17];
    // Band scope settings the device is really using
    qint64 f = ((qint64)p[UCP_BS0_FREQ] << 24) | ((qint64)p[UCP_BS0_FREQ + 1] << 16) |
               ((qint64)p[UCP_BS0_FREQ + 2] << 8) | (qint64)p[UCP_BS0_FREQ + 3];
    int r = p[UCP_BS0_RATE];
    if (r < BS0_RATES && (f != echoBs0Freq || r != echoBs0Rate))
    {
        echoBs0Freq = f;
        echoBs0Rate = r;
        bs0Mask = 0;                // drop the frame being assembled
        bs0SkipFrames = 1;          // and the next complete one: it may be from the old settings
    }
    // Attenuator / LNA the device uses: after a change the same - the frame being assembled
    // and the next complete one may have been captured (partly) with the old level
    {
        int a = p[UCP_ATT];
        bool l = p[UCP_LNA] != 0;
        if (a != echoAtt || l != echoLna)
        {
            if (echoAtt >= 0)
            {
                bs0Mask = 0;
                bs0SkipFrames = qMax(bs0SkipFrames, 1);
            }
            echoAtt = a;
            echoLna = l;
            echoAttLna = (a & 0xFF) | (l ? 0x100 : 0);
            echoAttMs = monoMs();
        }
    }
    {
        // The device knows only |centre|; frames of the requested |centre| are read with the
        // requested sign (the same capture serves +c and -c, only the reading differs)
        QMutexLocker lock(&ctrlMutex);
        if (f == bs0Freq)
            echoBs0Mirror = bs0MirrorReq;
    }

    bool first = false;
    {
        QMutexLocker lock(&ctrlMutex);
        if (!gotDefaults)
        {
            memcpy(ctrl, p, sizeof(ctrl));      // device defaults, kept as the base for our UCP
            gotDefaults = true;
            first = true;
        }
    }
    // PTT state reported by the device (relay on): to the program when it changes
    {
        outPwrRaw = p[UCP_OUT_POWER];
        swrRaw = p[UCP_SWR];
        bool ptt = p[UCP_PTT_STATE] != 0;
        devTxDelayMs = p[UCP_TX_DELAY];
        if (ptt != devPtt)
        {
            if (ptt)
                psPttMs = monoMs();     // PureSignal: the RF is steady UCP 58 + 6 ms later
            devPtt = ptt;
            emit devicePttChanged(ptt);
            if (!ptt)
                endTxHold();        // the device finished its TX: TX0 may go off now
        }
    }
    // Power, SWR, CW key - not used yet.

    if (!first && cwMode)
        sendUcp();                  // CW: our UCP after every UCP of the device (the PC key is sampled per UCP)
    if (first)
    {
        QString fw = QString::fromLatin1((const char *)p + UCP_FW_PREFIX, 4) +
                     QString::fromLatin1((const char *)p + UCP_FW_VERSION, 3);
        qDebug() << "MicronTrx: device defaults received, firmware" << fw
                 << "ATT" << (int)p[UCP_ATT] << "dB, LNA" << (int)p[UCP_LNA] << ", BPF bypass" << (int)p[UCP_BPF_BYPASS];
        emit deviceInfo("Device:   " + devInfo + "   F/W " + fw);
        sendUcp();                  // apply RX0 frequency and rate
    }
}

// ---------------------------------------------------------------------------
// Audio thread
// ---------------------------------------------------------------------------

void MicronTrx::setRxMargin(int samples)
{
    samples = qBound(256, samples, 8192);
    if (remoteOn)
        samples = qMax(samples, 6000);  // the network jitter (WiFi): 125 ms at least
    if (rxMarginSmp.exchange(samples) != samples)
        rxResync = true;
}

void MicronTrx::resetResampler()
{
    // RS_HIST zero samples of history, the next output is at the first new sample
    std::fill(lbI.begin(), lbI.begin() + RS_HIST, 0.0f);
    std::fill(lbQ.begin(), lbQ.begin() + RS_HIST, 0.0f);
    lbLen = RS_HIST;
    rsPos = RS_HIST;
    rsErrLp = rsErrLp2 = 0;
    rsTargetAdj = 0;
    rsRatio = 1.0 + rsInteg;
    prefilling = true;
    acqActive = false;
}

// ---------------------------------------------------------------------------
// TX0 - transmitter
// ---------------------------------------------------------------------------

void MicronTrx::setPcPtt(bool on)
{
    {
        QMutexLocker lock(&ctrlMutex);
        if (pcPtt == on)
            return;
        pcPtt = on;
    }
    if (hDev)
        sendUcp();
}

// Keyer of the device (UCP 50..57, 59), kept and sent with every UCP of ours
void MicronTrx::setKeyer(const KeyerSettings &k)
{
    {
        QMutexLocker lock(&ctrlMutex);
        keyer = k;
        keyerSet = true;
    }
    if (hDev)
        sendUcp();
}

void MicronTrx::setTxDelay(int ms)
{
    {
        QMutexLocker lock(&ctrlMutex);
        if (txDelaySet && txDelayMs == ms)
            return;
        txDelayMs = ms;
        txDelaySet = true;
    }
    if (hDev)
        sendUcp();
}

void MicronTrx::setSpeaker(bool on)
{
    {
        QMutexLocker lock(&ctrlMutex);
        if (spkSet && spkOn == on)
            return;
        spkOn = on;
        spkSet = true;
    }
    if (hDev)
        sendUcp();
}

void MicronTrx::setAttLna(int db, bool lna)
{
    {
        QMutexLocker lock(&ctrlMutex);
        if (attSet && attDb == db && lnaOn == lna)
            return;
        attDb = db;
        lnaOn = lna;
        attSet = true;
    }
    if (hDev)
        sendUcp();
}

void MicronTrx::setCwMode(bool on)
{
    if (cwMode == on)
        return;
    cwMode = on;
    if (!on)
        cwKey = false;
    if (hDev && running)
    {
        sendScp(streaming);         // TX0 enable follows (off in CW)
        sendUcp();
    }
}

void MicronTrx::setCwKey(bool on)
{
    on = on && cwMode;
    if (cwKey == on)
        return;
    cwKey = on;
    if (hDev)
        sendUcp();
}

void MicronTrx::setTxFreq(qint64 hz, bool send)
{
    {
        QMutexLocker lock(&ctrlMutex);
        if (txFreq == qAbs(hz))
            return;
        txFreq = qAbs(hz);
    }
    if (hDev && send)
        sendUcp();
}

void MicronTrx::setTxLevel(int level)
{
    level = qBound(0, level, 255);
    {
        QMutexLocker lock(&ctrlMutex);
        if (txLevel == level)
            return;
        txLevel = level;
    }
    if (hDev)
        sendUcp();
}

// Transmission on/off for the audio side: while off, nothing is written and the device gets zeros
// TX0 is enabled (SCP byte 14) all the time; TX0 samples are sent only for the transmission
// (not in CW): zeros until the TX ring is filled. After the transmission the samples (zeros) go
// on until the device reports the end of its own TX (UCP 42 = 0: relay hang, TX delay done), so
// that the FPGA transmitter finishes normally; at most TX_HOLD_MAX_MS.
void MicronTrx::setTxActive(bool on)
{
    if (on == txActive)
        return;
    if (on)
    {
        if (!txHold)
            txCredit = 0;
        txHold = false;
        txRestart = true;
        txActive = true;
    }
    else
    {
        txActive = false;
        if (devPtt)
        {
            txHoldSinceMs = monoMs();
            txHold = true;          // TX0 stays on with zeros, see onUcp / run
            return;
        }
    }
    if (hDev && running)
        sendScp(true);
}

// End of the hang: TX0 off
void MicronTrx::endTxHold()
{
    if (!txHold.exchange(false))
        return;
    if (hDev && running && !txActive)
        sendScp(true);
}

// Audio thread: TX IQ at the sound card rate. Resampled to the device rate with the ratio the
// RX0 resampler measured (rsRatio = device samples per sound card sample) and a small correction
// that keeps the TX ring at its target; linear interpolation (TX audio is narrow-band).
void MicronTrx::writeTx(const float *pI, const float *pQ, int count)
{
    if (!txActive || cwMode || count <= 0)
        return;
    if (txRestart.exchange(false))
    {
        txPos = 0.0;
        txLastI = txLastQ = 0.0f;
        txErrLp = 0.0;
    }
    int fill = (int)txRing.available();
    double dt = count / RS_FS;
    txErrLp += (fill - TX_TARGET - txErrLp) * (dt / (RS_LP_TAU + dt));
    double corr = 4.0 * RS_KP * txErrLp;
    if (corr >  RS_MAX_DEV) corr =  RS_MAX_DEV;
    if (corr < -RS_MAX_DEV) corr = -RS_MAX_DEV;
    // input samples per device sample; too many in the ring (corr > 0): fewer device samples
    // made (the sign was the other way: the fill ran away and the TX0 stream had gaps)
    double step = 1.0 / (rsRatio * (1.0 - corr));
    // positions: -1 = the last sample of the previous block, 0..count-1 = this block
    while (txPos < count - 1)
    {
        int ip = (int)floor(txPos);
        float fr = (float)(txPos - ip);
        float i0 = (ip < 0) ? txLastI : pI[ip], q0 = (ip < 0) ? txLastQ : pQ[ip];
        float i1 = pI[ip + 1], q1 = pQ[ip + 1];
        if (txRing.freeSpace() == 0)
            break;
        txRing.push(i0 + (i1 - i0) * fr, q0 + (q1 - q0) * fr);
        txPos += step;
    }
    txPos -= count;
    txLastI = pI[count - 1];
    txLastQ = pQ[count - 1];
}

// Reader thread: TX0 packets, one per 123 RX0 samples received (the device clock); zeros while
// not transmitting, before the TX ring is filled and on an underrun
void MicronTrx::sendTx0()
{
    if (model == RX)
        return;                         // a receiver
    if (txHold && monoMs() - txHoldSinceMs > TX_HOLD_MAX_MS)
    {
        qWarning() << "MicronTrx: no end of TX from the device (UCP 42), TX0 off";
        endTxHold();
    }
    if ((!txActive && !txHold) || cwMode)
    {
        txCredit = 0;               // not transmitting, or CW (keyed by the device): no samples
        txSendPrefill = true;
        if (txRing.available())
            txRing.skip(txRing.available());
        return;
    }
    if (txCredit < TX_SAMPLES_PER_PACKET)
        return;
    {
        // a stall of the PC: the backlog beyond SEND_MAX_AHEAD packets is dropped (the samples too)
        const int over = txCredit / TX_SAMPLES_PER_PACKET - SEND_MAX_AHEAD;
        if (over > 0)
        {
            txCredit -= over * TX_SAMPLES_PER_PACKET;
            stTxDropPk += over;
            if (txActive && !txSendPrefill)
                txRing.skip(qMin(txRing.available(), (unsigned)(over * TX_SAMPLES_PER_PACKET)));
        }
        const int n = txCredit / TX_SAMPLES_PER_PACKET;
        if (n > stTxBurst.load())
            stTxBurst = n;
    }
    std::vector<unsigned char> out;
    float bi[TX_SAMPLES_PER_PACKET], bq[TX_SAMPLES_PER_PACKET];
    while (txCredit >= TX_SAMPLES_PER_PACKET)
    {
        txCredit -= TX_SAMPLES_PER_PACKET;
        bool data = false;
        if (txActive)
        {
            unsigned avail = txRing.available();
            if (txSendPrefill && avail >= (unsigned)TX_TARGET)
                txSendPrefill = false;
            if (!txSendPrefill)
            {
                if (avail >= (unsigned)TX_SAMPLES_PER_PACKET)
                {
                    txRing.pop(bi, bq, TX_SAMPLES_PER_PACKET);
                    data = true;
                }
                else
                {
                    txSendPrefill = true;   // underrun: zeros, then wait for the target again
                    stTxUnderruns++;
                }
            }
        }
        else
        {
            txSendPrefill = true;
            if (txRing.available())
                txRing.skip(txRing.available());
        }
        size_t at = out.size();
        out.resize(at + 508, 0);
        unsigned char *pkt = &out[at];
        memcpy(pkt, PREAMBLE, 8);
        memcpy(pkt + 8, "TX0", 3);
        const qint64 pkN = (qint64)txSn++;
        pkt[11] = (unsigned char)(pkN & 0xFF);
        float sent[2 * TX_SAMPLES_PER_PACKET];  // PureSignal: exactly what goes out (zeros too)
        memset(sent, 0, sizeof(sent));
        if (data)
        {
            unsigned char *d = pkt + 16;
            for (int k = 0; k < TX_SAMPLES_PER_PACKET; k++, d += 4)
            {
                float fi = TX_SWAP_IQ ? bq[k] : bi[k];
                float fq = TX_SWAP_IQ ? bi[k] : bq[k];
                int vi = (int)lrintf(qBound(-1.0f, fi, 1.0f) * 32767.0f);
                int vq = (int)lrintf(qBound(-1.0f, fq, 1.0f) * 32767.0f);
                d[0] = (vi >> 8) & 0xFF; d[1] = vi & 0xFF;
                d[2] = (vq >> 8) & 0xFF; d[3] = vq & 0xFF;
                sent[2 * k] = vi * (1.0f / 32767.0f);
                sent[2 * k + 1] = vq * (1.0f / 32767.0f);
            }
        }
        psStore(pkN, sent);
    }
    usbWrite(out.data(), (int)out.size());
}

// ---------------------------------------------------------------------------
// PureSignal: the history of the sent samples, the stamps of RX0, the PS attenuator
// ---------------------------------------------------------------------------

// reader thread: one TX0 packet sent (number n), its samples as they went out
void MicronTrx::psStore(qint64 n, const float *iq)
{
    const int slot = (int)(n % PS_HIST);
    memcpy(&psHist[(size_t)slot * TX_SAMPLES_PER_PACKET * 2], iq, sizeof(float) * TX_SAMPLES_PER_PACKET * 2);
    psHistN[slot] = n;
}

void MicronTrx::setPsArmed(bool on)
{
    if (psArm.exchange(on) == on)
        return;
    qDebug().noquote() << (on ? QString("MicronTrx: PureSignal armed (RX0 on the TX frequency, PS attenuator %1 dB%2)")
                                    .arg(psAtt.load()).arg(psAttAuto.load() ? ", automatic" : "")
                              : QString("MicronTrx: PureSignal off"));
    if (hDev && running)
        sendUcp();
}

void MicronTrx::setPsAtt(bool autoAtt, int db)
{
    psAttAuto = autoAtt;
    const int v = qBound(0, db, 31);
    if (psAtt.exchange(v) != v && psArm.load() && hDev && running)
        sendUcp();
}

bool MicronTrx::psPop(PsRec &r)
{
    const unsigned rd = psRd.load(std::memory_order_relaxed);
    if (rd == psWr.load(std::memory_order_acquire))
        return false;
    r = psRing[rd % PS_RING];
    psRd.store(rd + 1, std::memory_order_release);
    return true;
}

MicronTrx::PsStat MicronTrx::psStat()
{
    PsStat s;
    s.used = psStUsed.exchange(0);
    s.skipped = psStSkip.exchange(0);
    s.clip = psStClip.exchange(0);
    s.nostamp = psStNoStamp.exchange(0);
    s.lost = psStLost.exchange(0);
    const float pk = psStPeak.exchange(0.0f);
    s.peakDb = pk > 0.0f ? 20.0f * log10f(pk) : -200.0f;
    s.att = psAtt.load();
    s.steady = psSteadyNow.load();
    return s;
}

// reader thread: an RX0 packet - its stamp; while armed and steady, the packet with the sent
// samples around its position into the ring (PsUnit aligns, interpolates and feeds WDSP)
void MicronTrx::psOnRx0(const unsigned char *p)
{
    if (!psArm.load(std::memory_order_relaxed))
    {
        psPrevN = -1;
        psSteadyNow = false;
        return;
    }
    const qint64 now = monoMs();
    // the RF is steady from PTT (UCP 42) + TX delay (UCP 58) + 6 ms (the 5.3 ms envelope) + 4 ms
    const bool steady = devPtt && (txActive || txHold) && now >= psPttMs + devTxDelayMs + 10;
    psSteadyNow = steady;
    const unsigned char *d = p + 16;
    // the feedback peak (the PS attenuator)
    float pk2 = 0.0f;
    if (steady)
    {
        for (int j = 0; j < RX_SAMPLES_PER_PACKET; j++)
        {
            const qint32 i = (qint32)(((quint32)d[6 * j] << 24) | ((quint32)d[6 * j + 1] << 16) | ((quint32)d[6 * j + 2] << 8)) >> 8;
            const qint32 q = (qint32)(((quint32)d[6 * j + 3] << 24) | ((quint32)d[6 * j + 4] << 16) | ((quint32)d[6 * j + 5] << 8)) >> 8;
            const float a = (float)i * (float)i + (float)q * (float)q;
            if (a > pk2)
                pk2 = a;
        }
        const float pk = sqrtf(pk2) * RX_SCALE;
        if (pk > psPeakWin)
            psPeakWin = pk;
        if (pk > psStPeak.load(std::memory_order_relaxed))
            psStPeak = pk;
        if (p[12])
            psPeakWin = 2.0f;           // CLIP: as above full scale
        if (now - psPeakMs >= 100)
        {
            // the automatic PS attenuator: the peak of 100 ms held at -20 .. -10 dBFS
            psPeakMs = now;
            if (psAttAuto.load() && psPeakWin > 0.0f)
            {
                const float db = 20.0f * log10f(psPeakWin);
                int a = psAtt.load(), na = a;
                if (db > -10.0f)
                    na = a + qMax(2, (int)ceilf(db + 15.0f));
                else if (db < -20.0f && db > -100.0f)
                    na = a - qMax(1, (int)floorf(-15.0f - db));
                na = qBound(0, na, 31);
                if (na != a)
                {
                    psAtt = na;
                    psSkip = qMax(psSkip, 6);   // ~15 ms: the new level settles (the gain changed)
                    qDebug().noquote() << QString("MicronTrx: PS attenuator %1 -> %2 dB (feedback peak %3 dBFS)")
                                          .arg(a).arg(na).arg(db, 0, 'f', 1);
                    sendUcp();
                }
            }
            psPeakWin = 0.0f;
        }
    }
    else
        psPeakMs = now;
    const int sn = p[13], k = p[14], ph = p[15];
    if (k == 0xFF || k >= TX_SAMPLES_PER_PACKET || txSn == 0)
    {
        psStNoStamp++;
        psPrevN = -1;                   // the next stamped packet: a discontinuity
        return;
    }
    // the full packet number of SN: the newest packet sent with these low 8 bits
    const qint64 last = (qint64)txSn - 1;
    const qint64 nPk = last - ((last - sn) & 0xFF);
    const qint64 N = nPk * TX_SAMPLES_PER_PACKET + k;
    const bool cont = psPrevN >= 0 && N == psPrevN + RX_SAMPLES_PER_PACKET && ph == psPrevPh;
    psPrevN = N;
    psPrevPh = ph;
    if (!cont)
        psSkip = qMax(psSkip, 2);       // this packet and the next one
    if (psSkip > 0)
    {
        psSkip--;
        psStSkip++;
        return;
    }
    if (!steady)
        return;
    if (p[12])
    {
        psStClip++;                     // CLIP: never used
        return;
    }
    const unsigned wr = psWr.load(std::memory_order_relaxed);
    if (wr - psRd.load(std::memory_order_acquire) >= (unsigned)PS_RING)
        return;                         // the PS thread is behind: this packet is not used
    PsRec &r = psRing[wr % PS_RING];
    r.n = N;
    r.ph = 8.0 * ph / 1600.0;
    for (int i = 0; i < PsRec::XLEN; i++)
    {
        const qint64 s = N - PsRec::XPRE + i;
        const qint64 pk = s / TX_SAMPLES_PER_PACKET;
        const int slot = (int)(pk % PS_HIST);
        if (s < 0 || psHistN[slot] != pk)
        {
            psStLost++;                 // not in the history (too old / not sent yet)
            return;
        }
        const float *h = &psHist[((size_t)slot * TX_SAMPLES_PER_PACKET + (size_t)(s - pk * TX_SAMPLES_PER_PACKET)) * 2];
        r.x[2 * i] = h[0];
        r.x[2 * i + 1] = h[1];
    }
    for (int j = 0; j < RX_SAMPLES_PER_PACKET; j++)
    {
        const qint32 i = (qint32)(((quint32)d[6 * j] << 24) | ((quint32)d[6 * j + 1] << 16) | ((quint32)d[6 * j + 2] << 8)) >> 8;
        const qint32 q = (qint32)(((quint32)d[6 * j + 3] << 24) | ((quint32)d[6 * j + 4] << 16) | ((quint32)d[6 * j + 5] << 8)) >> 8;
        r.y[2 * j] = i * RX_SCALE;
        r.y[2 * j + 1] = q * RX_SCALE;
    }
    psWr.store(wr + 1, std::memory_order_release);
    psStUsed++;
}

// ---------------------------------------------------------------------------
// RX1 - second receiver
// ---------------------------------------------------------------------------

void MicronTrx::setRx1(bool on)
{
    if (model == RX)
        on = false;                     // one receiver only
    if (rx1On == on)
        return;
    if (on)
        rx1Restart = true;          // the audio thread empties the ring and prefills again
    rx1On = on;
    if (hDev && running)
        sendScp(true);
}

void MicronTrx::setRx1Freq(qint64 hz, bool send)
{
    if (qAbs(hz) > 0xFFFFFFFFLL)
        return;
    {
        QMutexLocker lock(&ctrlMutex);
        if (rx1Freq == qAbs(hz) && rx1Mirror == (hz < 0))
            return;
        rx1Freq = qAbs(hz);
        rx1Mirror = hz < 0;
    }
    if (hDev && send)
        sendUcp();
}

// ---------- WB: RX1 for the wideband bandscope window (AetherSDR MicronUsb build 938) ----------
void MicronTrx::setWbRx1(bool on, int rate, int usbBytes)
{
    if (model == RX)
        on = false;                     // no RX1
    rate = qBound(0, rate, BS0_RATES - 1);
    {
        QMutexLocker lock(&ctrlMutex);
        if (wbOn == on && (!on || wbRate == rate))
            return;
        wbRate = rate;
    }
    if (!on)
        disarmRx1Capture();
    wbUsb = qBound(1024, usbBytes, 65536);
    const bool scp = wbOn != on;
    wbOn = on;
    setUsbTransfer(on ? wbUsb.load() : (int)READ_CHUNK);   // off: 1024, RX0 alone
    qDebug() << "MicronTrx: WB RX1" << (on ? "on," : "off,") << bs0SpanHz(rate) / 1000 << "kHz";
    if (hDev && running)
    {
        sendUcp();                      // the rate (and the frequency) first
        if (scp)
            sendScp(streaming);         // paused: the streams stay off
    }
}

void MicronTrx::setWbRx1Freq(qint64 hz)
{
    if (hz < 0 || hz > 0xFFFFFFFFLL)
        return;
    {
        QMutexLocker lock(&ctrlMutex);
        if (wbFreq == hz)
            return;
        wbFreq = hz;
    }
    if (hDev && wbOn)
        sendUcp();
}

void MicronTrx::setUsbTransfer(int bytes)
{
    usbXferReq = qBound(1024, bytes, 65536);
}

void MicronTrx::setBpfBypass(bool on)
{
    {
        QMutexLocker lock(&ctrlMutex);
        if (bpfSet && bpfBypass == on)
            return;
        bpfBypass = on;
        bpfSet = true;
    }
    qDebug() << "MicronTrx: BPF bypass" << (on ? "on" : "off");
    if (hDev)
        sendUcp();
}

void MicronTrx::armRx1Capture(qint64 freqHz, int settle, int count)
{
    QMutexLocker lock(&capMutex);
    capFreq = freqHz;
    capSettle = qMax(0, settle);
    capSkipped = 0;
    capCount = qMax(1, count);
    capI.clear();
    capQ.clear();
    capI.reserve((size_t)capCount);
    capQ.reserve((size_t)capCount);
    capReady = false;
    capArmed = true;
    capArmedFlag.store(true, std::memory_order_release);
}

void MicronTrx::disarmRx1Capture()
{
    QMutexLocker lock(&capMutex);
    capArmed = false;
    capReady = false;
    capArmedFlag.store(false, std::memory_order_release);
    std::vector<float>().swap(capI);    // the buffers given back
    std::vector<float>().swap(capQ);
}

bool MicronTrx::takeRx1Capture(std::vector<float> &i, std::vector<float> &q, qint64 *freqHz)
{
    QMutexLocker lock(&capMutex);
    if (!capReady)
        return false;
    capReady = false;
    i.swap(capI);
    q.swap(capQ);
    capI.clear();
    capQ.clear();
    if (freqHz)
        *freqHz = capFreq;
    return true;
}

void MicronTrx::onRx1(const unsigned char *p)
{
    if (wbOn)
    {
        // The WB window (AetherSDR MicronUsb::onRx1): the sequence (byte 11) and the capture
        const int seq = p[11];
        if (rx1LastSeq >= 0 && seq != ((rx1LastSeq + 1) & 0xFF))
            rx1SeqLost++;
        rx1LastSeq = seq;
        if (!capArmedFlag.load(std::memory_order_acquire))
            return;
        bool done = false;
        {
            QMutexLocker lock(&capMutex);
            if (!capArmed)
                return;
            int k = 0;
            if (capSkipped < capSettle)
            {
                k = qMin(RX_SAMPLES_PER_PACKET, capSettle - capSkipped);
                capSkipped += k;
            }
            const unsigned char *d = p + 16 + 6 * k;
            for (; k < RX_SAMPLES_PER_PACKET && (int)capI.size() < capCount; k++, d += 6)
            {
                qint32 i = (qint32)(((quint32)d[0] << 24) | ((quint32)d[1] << 16) | ((quint32)d[2] << 8)) >> 8;
                qint32 q = (qint32)(((quint32)d[3] << 24) | ((quint32)d[4] << 16) | ((quint32)d[5] << 8)) >> 8;
                capI.push_back(i * RX_SCALE);
                capQ.push_back(q * RX_SCALE);
            }
            if ((int)capI.size() >= capCount)
            {
                capArmed = false;
                capArmedFlag.store(false, std::memory_order_release);
                capReady = true;
                done = true;
            }
        }
        if (done)
            emit rx1Captured();
        return;
    }
    rx1LastSeq = -1;
    if (!rx1On || rx1Ring.freeSpace() < (unsigned)RX_SAMPLES_PER_PACKET)
        return;
    const unsigned char *d = p + 16;
    for (int k = 0; k < RX_SAMPLES_PER_PACKET; k++, d += 6)
    {
        qint32 i = (qint32)(((quint32)d[0] << 24) | ((quint32)d[1] << 16) | ((quint32)d[2] << 8)) >> 8;
        qint32 q = (qint32)(((quint32)d[3] << 24) | ((quint32)d[4] << 16) | ((quint32)d[5] << 8)) >> 8;
        rx1Ring.push(q * RX_SCALE, i * RX_SCALE);       // I/Q swapped as for RX0
    }
}

// RX1 goes through the RX0 resampler in the same pass (same positions, same ratio): RX0 and
// RX1 come from one device clock and arrive together, so readRx0() takes the same number of
// samples from both rings and interpolates both. Here only the result is copied.
int MicronTrx::readRx1(float *pI, float *pQ, int count)
{
    if (count <= 0)
        return 0;
    int n = qMin(count, rx1OutN);
    if (!rx1On || n <= 0)
        n = 0;
    if (n > 0)
    {
        memcpy(pI, rx1OutI.data(), sizeof(float) * n);
        memcpy(pQ, rx1OutQ.data(), sizeof(float) * n);
    }
    if (n < count)
    {
        memset(pI + n, 0, sizeof(float) * (count - n));
        memset(pQ + n, 0, sizeof(float) * (count - n));
    }
    rx1OutN = 0;
    return n;
}

int MicronTrx::readRx0(float *pI, float *pQ, int count)
{
    if (count <= 0)
        return 0;
    if (count > RS_LB_SIZE / 4)
        count = RS_LB_SIZE / 4;

    if (rxResync.exchange(false))
    {
        resetResampler();                           // the margin changed: fill to the new target
        rx1Restart = true;
    }
    const int target = 2 * count + rxMarginSmp.load();     // wanted fill, samples
    int avail = (running && hDev) ? (int)rx0Ring.available() : 0;
    rx1OutN = 0;
    bool rx1 = rx1On;
    if (rx1 && rx1Restart)
    {
        // RX1 (re)started: wait until its ring holds as much as the RX0 ring, then drop the
        // surplus, so that both rings are read at the same point in time from now on
        int a1 = (int)rx1Ring.available();
        if (rx1Phase == 0)
        {
            rx1Ring.skip(a1);       // old samples from before the restart
            a1 = 0;
            rx1Phase = 1;
        }
        if (a1 >= avail)
        {
            rx1Ring.skip(a1 - avail);
            std::fill(lb1I.begin(), lb1I.begin() + lbLen, 0.0f);
            std::fill(lb1Q.begin(), lb1Q.begin() + lbLen, 0.0f);
            rx1Restart = false;
            rx1Phase = 0;
        }
        else
            rx1 = false;            // not yet: RX1 gives zeros for this block
    }

    // USB data come in bursts (~580 samples every ~12 ms): count the samples the device
    // has produced since the last burst ("virtual" samples). Without this the saw-tooth
    // of the fill would modulate the ratio (= frequency modulation of the spectrum).
    double virt = (nowUs() - lastArrivalUs.load()) * 1e-6 * RS_FS;
    if (virt < 0) virt = 0;
    if (virt > RS_BURST_MAX) virt = RS_BURST_MAX;
    int fill = avail + (int)(lbLen - rsPos);       // samples not used yet
    stFill = fill;
    stTarget = target;

    // All decisions use the same value as the loop: fill + virtual samples
    int fillV = fill + (int)virt;

    if (prefilling)
    {
        if (fillV < target)
        {
            memset(pI, 0, sizeof(float) * count);
            memset(pQ, 0, sizeof(float) * count);
            return 0;
        }
        prefilling = false;
        rsErrLp = rsErrLp2 = 0;

        // Data kept coming while we waited: start exactly at the target,
        // otherwise the loop starts with a large error and a large ratio step.
        int excess = fillV - target;
        if (excess > avail)
            excess = avail;
        if (excess > 0)
        {
            rx0Ring.skip(excess);
            if (rx1)
                rx1Ring.skip(qMin(excess, (int)rx1Ring.available()));
            avail -= excess;
            fill -= excess;
            fillV -= excess;
        }

        acqActive = true;                           // start measuring the clock mismatch
        acqIn0 = totalIn.load();
        acqVirt0 = virt;
        acqOut = 0;
        acqN = acqSx = acqSy = acqSxx = acqSxy = 0;
    }

    // Acquisition: collect (played, received) points; at the end the slope - 1
    // is the clock mismatch, loaded into the integral of the loop.
    if (acqActive)
    {
        double x = acqOut;
        double y = (double)(unsigned)(totalIn.load() - acqIn0) + (virt - acqVirt0);
        acqN += 1; acqSx += x; acqSy += y; acqSxx += x * x; acqSxy += x * y;

        if (acqOut >= RS_ACQ_TIME * RS_FS)
        {
            double den = acqN * acqSxx - acqSx * acqSx;
            if (den > 0)
            {
                double mism = (acqN * acqSxy - acqSx * acqSy) / den - 1.0;
                if (mism >  RS_MAX_DEV) mism =  RS_MAX_DEV;
                if (mism < -RS_MAX_DEV) mism = -RS_MAX_DEV;
                rsInteg = mism;
                // The fill moved a little while the old estimate was used: take the
                // present level as the reference instead of correcting it (few ms only).
                rsTargetAdj = rsErrLp2;
                rsErrLp = rsErrLp2 = 0;
                stAcqPpm = (float)(mism * 1e6);
                stAcqNew = true;
            }
            acqActive = false;
        }
    }

    // Far too much data (the audio side stalled): drop the excess and start the loop again
    if (fillV > target + RS_DROP)
    {
        int drop = fillV - target;
        if (drop > avail)
            drop = avail;
        rx0Ring.skip(drop);
        if (rx1)
            rx1Ring.skip(qMin(drop, (int)rx1Ring.available()));
        stDropped += drop;
        avail -= drop;
        fill -= drop;
        fillV -= drop;
        rsErrLp = rsErrLp2 = 0;
    }

    // PI loop with two low-pass stages: ratio > 1 consumes the input faster when the buffer grows
    double dt = count / RS_FS;
    double a = dt / (RS_LP_TAU + dt);
    rsErrLp  += (fill + virt - target - rsTargetAdj - rsErrLp) * a;     // fill + virt, not rounded
    rsErrLp2 += (rsErrLp - rsErrLp2) * a;
    rsInteg += RS_KP / RS_TI * rsErrLp2 * dt;
    if (rsInteg >  RS_MAX_DEV) rsInteg =  RS_MAX_DEV;
    if (rsInteg < -RS_MAX_DEV) rsInteg = -RS_MAX_DEV;
    double dev = RS_KP * rsErrLp2 + rsInteg;
    if (dev >  RS_MAX_DEV) dev =  RS_MAX_DEV;
    if (dev < -RS_MAX_DEV) dev = -RS_MAX_DEV;
    rsRatio = 1.0 + dev;
    stPpm = (float)(dev * 1e6);

    // Take from the ring what this block needs
    int need = (int)(rsPos + (count - 1) * rsRatio) + RS_TAPS / 2 + 1;
    if (need > RS_LB_SIZE)
        need = RS_LB_SIZE;
    if (need > lbLen)
    {
        int take = need - lbLen;
        if (take > avail)
            take = avail;
        rx0Ring.pop(&lbI[lbLen], &lbQ[lbLen], (unsigned)take);
        if (rx1)
        {
            // same samples of RX1; if a packet of it is still on the way, zeros (rare)
            int t1 = qMin(take, (int)rx1Ring.available());
            rx1Ring.pop(&lb1I[lbLen], &lb1Q[lbLen], (unsigned)t1);
            if (t1 < take)
            {
                std::fill(lb1I.begin() + lbLen + t1, lb1I.begin() + lbLen + take, 0.0f);
                std::fill(lb1Q.begin() + lbLen + t1, lb1Q.begin() + lbLen + take, 0.0f);
            }
        }
        lbLen += take;
    }

    // Interpolate (negative frequency: Q negated = the mirror image)
    const float qSign = rx0Mirror ? -1.0f : 1.0f;
    int n = 0;
    for (; n < count; n++)
    {
        int ip = (int)rsPos;
        if (ip + RS_TAPS / 2 >= lbLen)
            break;                                  // not enough input
        double phase = (rsPos - ip) * RS_PHASES;
        int p = (int)phase;
        float fr = (float)(phase - p);
        const float *t0 = &firTab[p * RS_TAPS];
        const float *td = &firDiff[p * RS_TAPS];
        const float *xi = &lbI[ip - RS_HIST];
        const float *xq = &lbQ[ip - RS_HIST];
        float accI = 0, accQ = 0;
        for (int k = 0; k < RS_TAPS; k++)
        {
            float h = t0[k] + fr * td[k];
            accI += h * xi[k];
            accQ += h * xq[k];
        }
        pI[n] = accI;
        pQ[n] = qSign * accQ;
        if (rx1)
        {
            const float *yi = &lb1I[ip - RS_HIST];
            const float *yq = &lb1Q[ip - RS_HIST];
            float a1I = 0, a1Q = 0;
            for (int k = 0; k < RS_TAPS; k++)
            {
                float h = t0[k] + fr * td[k];
                a1I += h * yi[k];
                a1Q += h * yq[k];
            }
            rx1OutI[n] = a1I;
            rx1OutQ[n] = (rx1Mirror ? -1.0f : 1.0f) * a1Q;
        }
        rsPos += rsRatio;
    }

    if (n < count)
    {
        memset(pI + n, 0, sizeof(float) * (count - n));
        memset(pQ + n, 0, sizeof(float) * (count - n));
        stUnderruns++;
        stUnderrunsTotal++;
        resetResampler();
        rx1Restart = true;
        return n;
    }

    // Drop used samples, keep RS_HIST of history
    int used = (int)rsPos - RS_HIST;
    if (used > 0)
    {
        memmove(&lbI[0], &lbI[used], sizeof(float) * (lbLen - used));
        memmove(&lbQ[0], &lbQ[used], sizeof(float) * (lbLen - used));
        if (rx1)
        {
            memmove(&lb1I[0], &lb1I[used], sizeof(float) * (lbLen - used));
            memmove(&lb1Q[0], &lb1Q[used], sizeof(float) * (lbLen - used));
        }
        lbLen -= used;
        rsPos -= used;
    }
    if (acqActive)
        acqOut += count;
    rx1OutN = rx1 ? n : 0;
    return n;
}

// ---------------------------------------------------------------------------
// Audio codec NAU8810: SCP byte 15, CDR register writes, CDA speaker, CDC microphone
// ---------------------------------------------------------------------------

// SPKGAIN (R54): 0 = muted (SPKMT); else 20 log10(pct / 100) + 6 dB in 1 dB steps, -57 .. +6 dB.
// SPKZC = 1: the gain changes at once (datasheet 13.10.7)
int MicronTrx::codecVolReg(int pct, bool mute)
{
    if (mute || pct <= 0)
        return 0x080 | 0x040 | 0x039;
    // a wider range than the sound card: 100 % = 0 dB, 50 % = -9 dB, 10 % = -30 dB, 1 % = -57 dB
    const double db = 30.0 * log10(qMin(pct, 100) / 100.0);
    const int code = qBound(0, (int)lround(db) + 57, 63);
    return 0x080 | code;
}

// The address byte of a CDR pair for a 9-bit register write. The protocol (3.7) says only
// "addr, data"; the codec registers have 9 bits, so how the FPGA makes the 2-wire control byte
// is not known. Tried at the codec start (probe):
//   A: the 2-wire control byte itself, register << 1 | D8 (the reset: 0x01);
//   B: the register number, the FPGA shifts it (D8 cannot be sent; no reset: address 0 = skip);
//   C: D8 << 7 | register.
int MicronTrx::cdrAddr(int fmt, int reg, int val, int *data)
{
    *data = val & 0xFF;
    const int d8 = (val >> 8) & 1;
    if (fmt == 1)
        return reg & 0x7F;
    if (fmt == 2)
        return (d8 << 7) | (reg & 0x7F);
    return ((reg & 0x7F) << 1) | d8;
}

// One CDR packet: up to 8 (address byte, data byte) pairs in the given format
void MicronTrx::sendCdr(const std::vector<std::pair<int, int> > &w, int fmt)
{
    unsigned char pkt[32];
    memset(pkt, 0, sizeof(pkt));
    memcpy(pkt, PREAMBLE, 8);
    memcpy(pkt + 8, "CDR", 3);
    QString hex;
    int j = 0;                          // pairs placed
    for (size_t k = 0; k < w.size() && j < 8; k++)
    {
        int d;
        const int a = cdrAddr(fmt, w[k].first, w[k].second, &d);
        if (a == 0)
        {
            // the device: the first zero address ends the packet - such a write cannot be sent
            qWarning() << "MicronTrx: CDR: register" << w[k].first << "value" << w[k].second
                       << "gives the address byte 0, not sent";
            continue;
        }
        pkt[16 + 2 * j] = (unsigned char)a;
        pkt[17 + 2 * j] = (unsigned char)d;
        hex += QString(" R%1=%2[%3 %4]").arg(w[k].first, 2, 16, QChar('0')).arg(w[k].second, 3, 16, QChar('0'))
                   .arg(a, 2, 16, QChar('0')).arg(d, 2, 16, QChar('0'));
        j++;
    }
    if (j == 0)
        return;
    if (!(w.size() == 1 && w[0].first == NAU_SPKVOL))      // (the volume: too many while dragging)
        qDebug().noquote() << "MicronTrx: CDR format" << QString(QChar('A' + fmt)) << hex.toUpper();
    usbWrite(pkt, sizeof(pkt));
}

void MicronTrx::setCodec(bool mic, bool spk, bool micBoost20)
{
    // Changed on the fly (rare: a box ticked): the speaker or the microphone part powered up /
    // down, the Mic Boost = one PGA write; the first start or the last box off: SCP byte 15
    bool scp = false;
    {
        QMutexLocker lock(&codecMutex);
        rMic = mic;
        rSpk = spk;
        rBoost = micBoost20;
        const bool any = mic || spk;
        if (mic != cMic || spk != cSpk)
            cfgDirty = true;
        if (micBoost20 != cBoost)
            boostDirty = true;
        cMic = mic;
        cSpk = spk;
        cBoost = micBoost20;
        if (any)
        {
            offReq = false;
            if (!cScpOn)
            {
                cScpOn = true;              // SCP byte 15 = 1, then the set-up
                scp = true;
            }
            else if (codecPhase == CODEC_INIT && cfgDirty)
            {
                codecSteps.clear();         // the set-up again with the new choice
                codecPhase = CODEC_START;
                codecNextMs = monoMs() + CODEC_GAP_MS;
            }
        }
        else if (cScpOn)
        {
            if (cdcSent && (codecPhase == CODEC_INIT || codecPhase == CODEC_READY))
            {
                codecSteps.clear();         // muted and powered down first, then SCP byte 15 = 0
                codecPhase = CODEC_READY;
                offReq = true;
            }
            else
            {
                cScpOn = false;
                codecSteps.clear();
                scp = true;
            }
        }
        codecMicFlag = cdcSent && mic;
        codecSpkFlag = cdcSent && spk;
    }
    qDebug() << "MicronTrx: codec microphone" << mic << "speaker" << spk << "mic boost 10 dB" << micBoost20;
    if (scp && hDev && running)
        sendScp(streaming);
}

// the requested choice becomes the one used (codecMutex held; before the SCP of a start)
void MicronTrx::codecApplyRequest()
{
    cMic = rMic;
    cSpk = rSpk;
    cBoost = rBoost;
    cScpOn = cMic || cSpk;
    cfgDirty = boostDirty = volDirty = offReq = false;
}

bool MicronTrx::codecPending() const
{
    return false;                       // the changes are made on the fly
}

void MicronTrx::setCodecDacRight(bool on)
{
    QMutexLocker lock(&codecMutex);
    if (on == cDacR)
        return;
    cDacR = on;
    dacRDirty = true;
    qDebug() << "MicronTrx: codec DAC data from the right I2S slot (DACPHS)" << on;
}

void MicronTrx::setCodecLoopback(bool on)
{
    QMutexLocker lock(&codecMutex);
    if (on == cLoop)
        return;
    cLoop = on;
    loopDirty = true;
    qDebug() << "MicronTrx: codec loopback test (ADC -> DAC inside the codec)" << on;
}

void MicronTrx::setCodecVolume(int)
{
    // not used: the speaker gain is fixed (0 dB, full scale in = full scale out); the volume is
    // the level of the CDA samples (the program slider, as for the sound card)
}

// The full set-up after SCP byte 15 = 1 (codecMutex held). Power-up order of the datasheet
// (table 27, 5 V speaker mode): mode, references, clocks, ADC / DAC, mixers, outputs, DAC unmute.
void MicronTrx::codecInitSteps(int fmt)
{
    typedef std::pair<int, int> W;
    // the ADC runs also without the microphone box: its data (CDC) show that the codec works
    const int pwr2 = NAU_V_PWR2_MIC;
    const int pga = cBoost ? NAU_V_PGA_HI : NAU_V_PGA;
    // format B cannot write D8: no DCBUFEN, so the speaker in the 1.0x mode
    const int output = (fmt == 1) ? 0x002 : NAU_V_OUTPUT;
    CodecStep st;
    st.fmt = fmt;
    st.spkData = 0;
    st.scpOff = false;
    // 1. software reset
    st.w = { W(NAU_RESET, NAU_V_RESET) };
    st.waitMs = CODEC_GAP_MS;
    codecSteps.push_back(st);
    st.spkData = -1;
    // 2. clocks (MCLK / 1, slave), the interface (I2S, 16 bit), 48 kHz, the 1.5x speaker mode,
    //    the ADC data in both slots; VREF up through 3 kOhm (fast) with the analogue bias
    st.w = { W(NAU_CLK1, NAU_V_CLK1), W(NAU_CLK2, NAU_V_CLK2), W(NAU_AIF, NAU_V_AIF | (cDacR ? 0x004 : 0x000)),
             W(NAU_COMPAND, 0x000), W(NAU_OUTPUT, output), W(NAU_ADCOUT, NAU_V_ADCOUT),
             W(NAU_PWR1, NAU_V_PWR1_FAST) };
    st.waitMs = CODEC_VREF_MS;
    codecSteps.push_back(st);
    // 3. VREF 80 kOhm; the ADC (128x, no high pass, 0 dB), the input (MIC+ -> PGA 0 dB -> boost
    //    0 / +20 dB), the DAC (128x, 0 dB, soft muted for now)
    st.w = { W(NAU_PWR1, NAU_V_PWR1_RUN), W(NAU_ADC, NAU_V_ADC), W(NAU_ADCVOL, NAU_V_VOL_0DB),
             W(NAU_INPUT, NAU_V_INPUT), W(NAU_PGA, pga), W(NAU_ADCBOOST, 0x000),
             W(NAU_DAC, NAU_V_DAC_MUTE), W(NAU_DACVOL, NAU_V_VOL_0DB) };
    st.waitMs = CODEC_GAP_MS;
    codecSteps.push_back(st);
    // 4. the microphone limiter (ALC limiter mode, no noise gate), the BTL tie-off; then no DAC limiter; DAC -> speaker mixer; the speaker gain; power: ADC path, DAC +
    //    mixer, then the BTL outputs
    st.w = { W(NAU_NGATE, 0x000), W(NAU_ALC2, NAU_V_ALC2), W(NAU_ALC3, NAU_V_ALC3), W(NAU_ALC1, NAU_V_ALC_ON) };
    st.waitMs = CODEC_GAP_MS;
    codecSteps.push_back(st);
    st.w = { W(NAU_DACLIM1, NAU_V_DACLIM1), W(NAU_DACLIM2, 0x000),
             W(NAU_SPKMIX, NAU_V_SPKMIX), W(NAU_SPKVOL, NAU_V_SPKVOL), W(NAU_PWR2, pwr2),
             W(NAU_PWR3, cSpk ? NAU_V_PWR3_DAC : 0), W(NAU_PWR3, cSpk ? NAU_V_PWR3_SPK : 0) };
    st.waitMs = cSpk ? CODEC_SPK_MS : CODEC_GAP_MS;
    codecSteps.push_back(st);
    // 5. the DAC unmuted; the speaker audio from now on
    st.w = { W(NAU_DAC, NAU_V_DAC_RUN) };
    st.waitMs = CODEC_GAP_MS;
    st.spkData = cSpk ? 1 : 0;
    codecSteps.push_back(st);
    aMic = cMic;
    aSpk = cSpk;
    cfgDirty = boostDirty = volDirty = false;
    loopDirty = cLoop;                  // the test (if on) after the set-up
}

// The CDR format probe (codecMutex held). The microphone data (CDC) show whether the writes reach
// the codec: the ADC on (PGA +12 dB) - noise; the PGA boost +20 dB (bit 8 of R47) - louder if bit 8
// is written; the ADC off - (near) zero.
void MicronTrx::codecProbeSteps(int fmt)
{
    typedef std::pair<int, int> W;
    CodecStep st;
    st.fmt = fmt;
    st.spkData = 0;
    st.w = { W(NAU_RESET, NAU_V_RESET) };
    st.waitMs = CODEC_GAP_MS;
    codecSteps.push_back(st);
    st.spkData = -1;
    st.w = { W(NAU_CLK1, NAU_V_CLK1), W(NAU_CLK2, NAU_V_CLK2), W(NAU_AIF, NAU_V_AIF), W(NAU_ADCOUT, NAU_V_ADCOUT),
             W(NAU_PWR3, 0), W(NAU_PWR1, NAU_V_PWR1_FAST) };
    st.waitMs = 100;
    codecSteps.push_back(st);
    st.w = { W(NAU_PWR1, NAU_V_PWR1_RUN), W(NAU_ADC, NAU_V_ADC), W(NAU_ADCVOL, NAU_V_VOL_0DB), W(NAU_INPUT, NAU_V_INPUT),
             W(NAU_PGA, 0x020), W(NAU_ADCBOOST, 0x000), W(NAU_ALC1, NAU_V_ALC1), W(NAU_PWR2, NAU_V_PWR2_MIC) };
    st.waitMs = 250;
    codecSteps.push_back(st);
    st.w.clear();
    st.action = PROBE_MEASURE;          // the ADC on, no boost: 300 ms
    st.waitMs = 300;
    codecSteps.push_back(st);
    st.w = { W(NAU_ADCBOOST, NAU_V_BOOST20) };
    st.action = PROBE_EVAL_ON;
    st.waitMs = 200;
    codecSteps.push_back(st);
    st.w.clear();
    st.action = PROBE_MEASURE;          // the ADC on, boost +20 dB (bit 8): 300 ms
    st.waitMs = 300;
    codecSteps.push_back(st);
    st.w = { W(NAU_PWR2, 0) };
    st.action = PROBE_EVAL_BOOST;
    st.waitMs = 250;
    codecSteps.push_back(st);
    st.w.clear();
    st.action = PROBE_MEASURE;          // the ADC off: 300 ms
    st.waitMs = 300;
    codecSteps.push_back(st);
    st.action = PROBE_EVAL_OFF;
    st.waitMs = CODEC_GAP_MS;
    codecSteps.push_back(st);
}

// Reader thread: the codec state machine, one CDR packet at most per call, CODEC_GAP_MS apart
void MicronTrx::codecTick()
{
    if (model == RX)
        return;                         // no codec
    typedef std::pair<int, int> W;
    static const char *fmtName[3] = { "A (reg << 1 | D8)", "B (reg, D8 lost)", "C (D8 << 7 | reg)" };
    std::vector<W> w;
    int wfmt = 0;
    bool scpOff = false;
    {
        QMutexLocker lock(&codecMutex);
        if (codecPhase == CODEC_OFF || !hDev)
            return;
        const qint64 now = monoMs();
        if (now < codecNextMs)
            return;
        if (codecPhase == CODEC_START && reinitNoProbe)
        {
            // the watchdog: the codec answered before - the set-up at once, without the self-test
            reinitNoProbe = false;
            cdcArmed = false;
            codecSteps.clear();
            codecInitSteps(cdrFmt);
            codecPhase = CODEC_INIT;
            qDebug() << "MicronTrx: codec set-up again (microphone" << cMic << "speaker" << cSpk << ")";
        }
        else if (codecPhase == CODEC_START)
        {
            reinitNoProbe = false;
            // CDR = the 2-wire bytes of the codec (format A, as the FPGA does it); the self-test shows
            // whether the codec answers (the other formats stay in the code, not tried)
            probeOrder.clear();
            const int f = 0;
            codecSteps.clear();
            codecProbeSteps(f);
            codecPhase = CODEC_PROBE;
            probeNoAnswer = false;
            cdcArmed = false;
            qDebug() << "MicronTrx: codec set-up (microphone" << cMic << "speaker" << cSpk
                     << "), self-test first";
        }
        // watchdog: the microphone data were alive and are zero now for 0.3 s - the codec has lost
        // its settings (reset / power by the device?): set up again
        if (codecPhase == CODEC_READY && codecSteps.empty())
        {
            if (cdcZeroRun == 0 && !probeNoAnswer)
                cdcArmed = true;
            if (cdcArmed && cdcZeroRun >= 14400 && now - codecReinitMs > 3000)
            {
                qWarning() << "MicronTrx: codec: the microphone data (CDC) are zero for" << cdcZeroRun / 48
                           << "ms - the codec lost its settings? (not set up again: once per start)";
                codecReinitMs = now;
                cdcArmed = false;
            }
        }
        if (codecSteps.empty())
        {
            if (codecPhase == CODEC_INIT)
            {
                codecPhase = CODEC_READY;
                codecStateA = probeNoAnswer ? CODEC_ST_NOANSWER : CODEC_ST_READY;
                qDebug() << "MicronTrx: codec ready" << (probeNoAnswer ? "(but it gave no answer)" : "");
            }
            CodecStep st;
            st.fmt = cdrFmt;
            st.spkData = -1;
            st.scpOff = false;
            st.waitMs = CODEC_GAP_MS;
            if (offReq)
            {
                offReq = false;
                st.w = { W(NAU_DAC, NAU_V_DAC_MUTE), W(NAU_SPKVOL, codecVolReg(0, true)) };
                st.waitMs = 50;
                st.spkData = 0;
                codecSteps.push_back(st);
                st.w = { W(NAU_PWR3, 0), W(NAU_PWR2, 0), W(NAU_PWR1, 0) };
                st.waitMs = CODEC_GAP_MS;
                st.spkData = -1;
                codecSteps.push_back(st);
                st.w.clear();
                st.scpOff = true;
                codecSteps.push_back(st);
                aMic = aSpk = false;
            }
            else if (cfgDirty)
            {
                cfgDirty = volDirty = false;   // (the boost: its own step next)
                const int pwr2 = NAU_V_PWR2_MIC;  // always (see codecInitSteps)
                const int boost = 0;   // R47: the PGA boost not used (the gain is the PGA)
                if (aSpk && !cSpk)
                {
                    // speaker off: muted, then powered down
                    st.w = { W(NAU_DAC, NAU_V_DAC_MUTE), W(NAU_SPKVOL, codecVolReg(0, true)) };
                    st.waitMs = 50;
                    st.spkData = 0;
                    codecSteps.push_back(st);
                    st.w = { W(NAU_PWR3, 0), W(NAU_PWR2, pwr2), W(NAU_ADCBOOST, boost) };
                    st.waitMs = CODEC_GAP_MS;
                    st.spkData = -1;
                    codecSteps.push_back(st);
                }
                else if (!aSpk && cSpk)
                {
                    // speaker on: powered up muted, CODEC_SPK_MS, unmuted
                    st.w = { W(NAU_PWR2, pwr2), W(NAU_ADCBOOST, boost), W(NAU_DAC, NAU_V_DAC_MUTE),
                             W(NAU_SPKVOL, NAU_V_SPKVOL), W(NAU_PWR3, NAU_V_PWR3_DAC),
                             W(NAU_PWR3, NAU_V_PWR3_SPK) };
                    st.waitMs = CODEC_SPK_MS;
                    st.spkData = 0;
                    codecSteps.push_back(st);
                    st.w = { W(NAU_DAC, NAU_V_DAC_RUN) };
                    st.waitMs = CODEC_GAP_MS;
                    st.spkData = 1;
                    codecSteps.push_back(st);
                }
                else
                {
                    st.w = { W(NAU_PWR2, pwr2), W(NAU_ADCBOOST, boost), W(NAU_SPKVOL, NAU_V_SPKVOL) };
                    codecSteps.push_back(st);
                }
                aMic = cMic;
                aSpk = cSpk;
            }
            else if (loopDirty)
            {
                // the test: ADC -> DAC inside the codec, loud: PGA +35.25 dB, PGA boost +20 dB, the
                // ALC (limiter) off, the DAC volume boost +12 dB; off: all back
                loopDirty = false;
                if (cLoop)
                    st.w = { W(NAU_ALC1, NAU_V_ALC_OFF), W(NAU_PGA, 0x03F), W(NAU_ADCBOOST, NAU_V_BOOST20),
                             W(NAU_DACLIM2, 0x00C), W(NAU_COMPAND, 0x001) };
                else
                    st.w = { W(NAU_COMPAND, 0x000), W(NAU_DACLIM2, 0x000), W(NAU_ADCBOOST, 0x000),
                             W(NAU_PGA, cBoost ? NAU_V_PGA_HI : NAU_V_PGA), W(NAU_ALC1, NAU_V_ALC_ON) };
                codecSteps.push_back(st);
            }
            else if (dacRDirty)
            {
                dacRDirty = false;
                st.w = { W(NAU_AIF, NAU_V_AIF | (cDacR ? 0x004 : 0x000)) };
                codecSteps.push_back(st);
            }
            else if (boostDirty)
            {
                boostDirty = false;
                // the gain of the limiter: the PGA written with the ALC off, then the ALC on again
                st.w = { W(NAU_ALC1, NAU_V_ALC_OFF), W(NAU_PGA, cBoost ? NAU_V_PGA_HI : NAU_V_PGA),
                         W(NAU_ALC1, NAU_V_ALC_ON) };
                codecSteps.push_back(st);
            }
            else if (volDirty)
            {
                volDirty = false;
                st.w = { W(NAU_SPKVOL, NAU_V_SPKVOL) };
                codecSteps.push_back(st);
            }
            if (codecSteps.empty())
                return;
        }
        CodecStep st = codecSteps.front();
        codecSteps.pop_front();
        w = st.w;
        wfmt = st.fmt;
        codecNextMs = now + qMax(CODEC_GAP_MS, st.waitMs);
        if (st.action == PROBE_MEASURE)
            cdcWin.reset();
        else if (st.action == PROBE_EVAL_ON)
        {
            probeOnRms = cdcWin.n >= 1000 ? cdcWin.acRms() : 0.0;
            probeOnNz = cdcWin.n >= 1000 ? cdcWin.nzFrac() : 0.0;
        }
        else if (st.action == PROBE_EVAL_BOOST)
        {
            probeBoostRms = cdcWin.n >= 1000 ? cdcWin.acRms() : 0.0;
            probeBoostNz = cdcWin.n >= 1000 ? cdcWin.nzFrac() : 0.0;
        }
        else if (st.action == PROBE_EVAL_OFF)
        {
            const double offRms = cdcWin.acRms(), offNz = cdcWin.nzFrac();
            const double onRms = qMax(probeOnRms, probeBoostRms), onNz = qMax(probeOnNz, probeBoostNz);
            const bool works = cdcWin.n >= 1000 && onNz > 0.3 && onRms >= 1.0
                               && (offRms < 0.5 * onRms || offNz < 0.5 * onNz);
            const bool d8 = works && probeBoostRms > 2.0 * probeOnRms;     // the boost (bit 8) took effect
            qDebug().noquote().nospace() << "MicronTrx: codec probe, CDR format " << fmtName[st.fmt]
                               << ": ADC on " << QString::number(probeOnRms, 'f', 2) << " LSB rms ("
                               << QString::number(100.0 * probeOnNz, 'f', 1) << " % non-zero), +20 dB boost "
                               << QString::number(probeBoostRms, 'f', 2) << " LSB rms, ADC off "
                               << QString::number(offRms, 'f', 2) << " LSB rms ("
                               << QString::number(100.0 * offNz, 'f', 1) << " % non-zero), " << qint64(cdcWin.n)
                               << " samples -> " << (works ? (d8 ? "the codec answers, bit 8 written"
                                                                 : "the codec answers, bit 8 NOT written")
                                                           : "no answer");
            codecSteps.clear();
            if (works || probeOrder.empty())
            {
                if (works)
                {
                    // A: bit 8 is part of the control byte. C without bit 8 working = B (bit 8 lost)
                    cdrFmt = (st.fmt == 2 && !d8) ? 1 : st.fmt;
                    cdrGood = cdrFmt;
                    if (cdrFmt == 1)
                        qWarning() << "MicronTrx: codec: bit 8 of a register cannot be written (format B): no"
                                      " Mic Boost 20 dB, the speaker in the 1.0x mode (needs DCBUFEN, bit 8 of R1)";
                }
                else
                {
                    cdrFmt = cdrGood >= 0 ? cdrGood : 0;
                    probeNoAnswer = true;
                    qWarning() << "MicronTrx: codec self-test: the microphone data (CDC) do not change when the"
                                  " ADC is switched on and off - the register writes do not reach the codec,"
                                  " the codec has no clock / power, or its I2S data do not reach the PC";
                }
                cdrFmtA = cdrFmt;
                codecInitSteps(cdrFmt);
                codecPhase = CODEC_INIT;
            }
            else
            {
                const int f = probeOrder.front();
                probeOrder.erase(probeOrder.begin());
                codecProbeSteps(f);
                qDebug() << "MicronTrx: codec probe, trying CDR format" << fmtName[f];
            }
        }
        if (st.spkData >= 0)
            spkDataOk = (st.spkData != 0);
        if (st.scpOff)
        {
            cScpOn = false;                 // the codec off (SCP byte 15 = 0, below)
            scpOff = true;
        }
    }
    if (!w.empty())
        sendCdr(w, wfmt);
    if (scpOff)
    {
        qDebug() << "MicronTrx: codec off";
        sendScp(streaming);
    }
}

// Stop / close: the codec muted and powered down before SCP byte 15 = 0 (GUI thread)
void MicronTrx::codecPowerDownNow()
{
    if (model == RX)
        return;
    typedef std::pair<int, int> W;
    bool on;
    {
        QMutexLocker lock(&codecMutex);
        on = cdcSent && codecPhase != CODEC_OFF && codecPhase != CODEC_START;
        codecPhase = CODEC_OFF;
        codecSteps.clear();
        spkDataOk = false;
    }
    if (!on || !hDev)
        return;
    sendCdr({ W(NAU_DAC, NAU_V_DAC_MUTE), W(NAU_SPKVOL, codecVolReg(0, true)) }, cdrFmt);
    QThread::msleep(50);
    sendCdr({ W(NAU_PWR3, 0), W(NAU_PWR2, 0), W(NAU_PWR1, 0) }, cdrFmt);
    QThread::msleep(CODEC_GAP_MS);
}

// CDC: 123 microphone samples, 16 bit, MSB first (reader thread)
void MicronTrx::onCdc(const unsigned char *p)
{
    stCdc++;
    {
        // the statistics of the data (the probe, the log, the level on the Options page)
        const unsigned char *d = p + 16;
        for (int k = 0; k < CDA_SAMPLES; k++, d += 2)
        {
            const double v = (qint16)(((unsigned)d[0] << 8) | d[1]);
            for (CdcStat *c : { &cdcWin, &cdcLog, &cdcMeter })
            {
                c->n += 1.0;
                c->sum += v;
                c->sumsq += v * v;
                if (v != 0.0)
                    c->nz += 1.0;
                if (fabs(v) > c->peak)
                    c->peak = fabs(v);
            }
        }
        {
            const unsigned char *z = p + 16;
            bool all = true;
            for (int k = 0; k < 2 * CDA_SAMPLES; k++)
                if (z[k])
                {
                    all = false;
                    break;
                }
            cdcZeroRun = all ? cdcZeroRun + CDA_SAMPLES : 0;
        }
        if (cdcMeter.n >= 24000)
        {
            const double rms = sqrt(cdcMeter.sumsq / cdcMeter.n);
            micLevelDb = (float)(rms > 0.0 ? 20.0 * log10(rms / 32768.0) : -200.0);
            cdcMeter.reset();
        }
    }
    if (!codecMicFlag || micRing.freeSpace() < (unsigned)CDA_SAMPLES)
        return;
    const unsigned char *d = p + 16;
    for (int k = 0; k < CDA_SAMPLES; k++, d += 2)
    {
        const qint16 v = (qint16)(((unsigned)d[0] << 8) | d[1]);
        micRing.push(v * (1.0f / 32768.0f), 0.0f);
    }
}

// Audio thread: the microphone at the sound card rate. The device clock and the sound card clock
// differ a little: rsRatio of the RX0 resampler (device samples per sound card sample) and a small
// correction keep the ring at 2 blocks + the RX margin (the same delay as the receiver); linear
// interpolation (speech).
int MicronTrx::readCodecMic(float *out, int count)
{
    if (count <= 0)
        return 0;
    if (!codecMicFlag || !running || !hDev)
    {
        memset(out, 0, sizeof(float) * count);
        micPrefill = true;
        if (micRing.available())
            micRing.skip(micRing.available());
        return 0;
    }
    if (count > (int)micLb.size() / 4)
        count = (int)micLb.size() / 4;
    const int target = 2 * count + rxMarginSmp.load();
    int avail = (int)micRing.available();
    if (micPrefill)
    {
        if (avail < target)
        {
            memset(out, 0, sizeof(float) * count);
            return 0;
        }
        micRing.skip(avail - target);       // start exactly at the target
        avail = target;
        micLbLen = 0;
        micPos = 0.0;
        micErrLp = 0.0;
        micPrefill = false;
    }
    int fill = avail + (int)(micLbLen - micPos);
    if (fill > target + 4096)               // the audio side stalled: back to the target at once
    {
        int drop = qMin(fill - target, avail);
        micRing.skip(drop);
        avail -= drop;
        fill -= drop;
        micErrLp = 0.0;
    }
    const double dt = count / RS_FS;
    micErrLp += (fill - target - micErrLp) * (dt / (RS_LP_TAU + dt));
    double corr = 4.0 * RS_KP * micErrLp;
    if (corr >  RS_MAX_DEV) corr =  RS_MAX_DEV;
    if (corr < -RS_MAX_DEV) corr = -RS_MAX_DEV;
    const double step = rsRatio * (1.0 + corr);     // device samples per output sample
    // samples needed in the local buffer: up to the last position + 1
    const int need = (int)floor(micPos + (count - 1) * step) + 2;
    if (need > (int)micLb.size())
    {
        memset(out, 0, sizeof(float) * count);
        micPrefill = true;
        return 0;
    }
    if (need > micLbLen)
    {
        const int take = need - micLbLen;
        if (take > avail)
        {
            memset(out, 0, sizeof(float) * count);      // underrun: wait for the target again
            micPrefill = true;
            stMicUnder++;
            return 0;
        }
        if ((int)micDq.size() < take)
            micDq.resize(take);
        micRing.pop(&micLb[micLbLen], micDq.data(), (unsigned)take);
        micLbLen += take;
    }
    for (int k = 0; k < count; k++)
    {
        const double t = micPos + k * step;
        const int i = (int)t;
        const float fr = (float)(t - i);
        out[k] = micLb[i] + (micLb[i + 1] - micLb[i]) * fr;
    }
    micPos += count * step;
    const int used = (int)micPos;
    if (used > 0)
    {
        memmove(&micLb[0], &micLb[used], sizeof(float) * (micLbLen - used));
        micLbLen -= used;
        micPos -= used;
    }
    return count;
}

// Audio thread: the speaker audio (sound card rate) -> CDA ring (device rate), as writeTx
void MicronTrx::writeCodecSpk(const float *x, int count)
{
    if (!codecSpkFlag || count <= 0)
    {
        cdaRestart = true;
        return;
    }
    if (cdaRestart.exchange(false))
    {
        cdaPos = 0.0;
        cdaLast = 0.0f;
        cdaErrLp = 0.0;
    }
    const int target = qMax(CDA_TARGET_MIN, count + 1024);
    cdaTarget = target;
    const int fill = (int)cdaRing.available();
    const double dt = count / RS_FS;
    cdaErrLp += (fill - target - cdaErrLp) * (dt / (RS_LP_TAU + dt));
    double corr = 4.0 * RS_KP * cdaErrLp;
    if (corr >  RS_MAX_DEV) corr =  RS_MAX_DEV;
    if (corr < -RS_MAX_DEV) corr = -RS_MAX_DEV;
    const double step = 1.0 / (rsRatio * (1.0 - corr));    // input samples per device sample
    while (cdaPos < count - 1)
    {
        const int ip = (int)floor(cdaPos);
        const float fr = (float)(cdaPos - ip);
        const float a = (ip < 0) ? cdaLast : x[ip], b = x[ip + 1];
        if (cdaRing.freeSpace() == 0)
        {
            cdaPos = count - 1;         // the ring is full: the rest of this block is dropped
            break;                      // (cdaPos must stay within the block, see below)
        }
        cdaRing.push(a + (b - a) * fr, 0.0f);
        cdaPos += step;
    }
    cdaPos -= count;
    cdaLast = x[count - 1];
}

// Reader thread: CDA packets, one per 123 RX0 samples (the device clock); zeros until the codec
// is ready (speaker powered up 250 ms before), before the ring is filled and on an underrun
void MicronTrx::sendCda()
{
    if (model == RX)
        return;
    if (!codecSpkFlag)
    {
        cdaCredit = 0;
        cdaPrefill = true;
        if (cdaRing.available())
            cdaRing.skip(cdaRing.available());
        return;
    }
    if (cdaCredit < CDA_SAMPLES)
        return;
    {
        // a stall of the PC: the backlog beyond SEND_MAX_AHEAD packets is dropped (the samples too)
        const int over = cdaCredit / CDA_SAMPLES - SEND_MAX_AHEAD;
        if (over > 0)
        {
            cdaCredit -= over * CDA_SAMPLES;
            stCdaDropPk += over;
            if (!cdaPrefill)
                cdaRing.skip(qMin(cdaRing.available(), (unsigned)(over * CDA_SAMPLES)));
        }
        const int n = cdaCredit / CDA_SAMPLES;
        if (n > stCdaBurst.load())
            stCdaBurst = n;
    }
    const bool data = spkDataOk;
    std::vector<unsigned char> out;
    float bs[CDA_SAMPLES], bq[CDA_SAMPLES];
    while (cdaCredit >= CDA_SAMPLES)
    {
        cdaCredit -= CDA_SAMPLES;
        bool have = false;
        const unsigned avail = cdaRing.available();
        if (!data)
        {
            cdaPrefill = true;
            if (avail)
                cdaRing.skip(avail);
        }
        else
        {
            if (cdaPrefill && avail >= (unsigned)cdaTarget.load())
                cdaPrefill = false;
            if (!cdaPrefill)
            {
                if (avail >= (unsigned)CDA_SAMPLES)
                {
                    cdaRing.pop(bs, bq, CDA_SAMPLES);
                    have = true;
                    float pk = cdaPeak.load();
                    for (int k = 0; k < CDA_SAMPLES; k++)
                        pk = qMax(pk, fabsf(bs[k]));
                    cdaPeak = pk;
                }
                else
                {
                    cdaPrefill = true;
                    stCdaUnder++;
                }
            }
        }
        const size_t at = out.size();
        out.resize(at + 262, 0);
        unsigned char *pkt = &out[at];
        memcpy(pkt, PREAMBLE, 8);
        memcpy(pkt + 8, "CDA", 3);
        pkt[11] = (unsigned char)(cdaSn++ & 0xFF);
        if (have)
        {
            unsigned char *d = pkt + 16;
            for (int k = 0; k < CDA_SAMPLES; k++, d += 2)
            {
                const int v = (int)lrintf(qBound(-1.0f, bs[k], 1.0f) * 32767.0f);
                d[0] = (v >> 8) & 0xFF;
                d[1] = v & 0xFF;
            }
        }
    }
    usbWrite(out.data(), (int)out.size());
}

// ---------------------------------------------------------------------------
// SDR-Micron (receiver): the panorama frames from the RX0 IQ
// ---------------------------------------------------------------------------

static const float RXM_SCALE_DB = 12.05f;     // see rxModelSamples

static void fft2048(std::vector<float> &re, std::vector<float> &im)
{
    const int n = (int)re.size();
    for (int i = 1, j = 0; i < n; i++)
    {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j)
        {
            std::swap(re[i], re[j]);
            std::swap(im[i], im[j]);
        }
    }
    for (int len = 2; len <= n; len <<= 1)
    {
        const double ang = -2.0 * RS_PI / len;
        const float wr = (float)cos(ang), wi = (float)sin(ang);
        for (int i = 0; i < n; i += len)
        {
            float cr = 1.0f, ci = 0.0f;
            for (int k = 0; k < len / 2; k++)
            {
                const int a = i + k, b = a + len / 2;
                const float tr = re[b] * cr - im[b] * ci, ti = re[b] * ci + im[b] * cr;
                re[b] = re[a] - tr;
                im[b] = im[a] - ti;
                re[a] += tr;
                im[a] += ti;
                const float nr = cr * wr - ci * wi;
                ci = cr * wi + ci * wr;
                cr = nr;
            }
        }
    }
}

// 48 kHz IQ (I, Q as DttSP takes them) -> a frame of 2048 bins every 1024 samples (Blackman-Harris,
// half overlapped; 23.4 Hz bins, ~47 frames / s), dBFS (a full scale tone = 0 dB), put into the
// band scope queue as a "half" frame of rate 0 (48 kHz) centred on the receiver frequency
void MicronTrx::rxModelSamples(const float *iq, int n, bool mirror)
{
    // 192 kHz: an FFT of 2048 (93.75 Hz) every 4096 samples (~47 frames / s, as the TRX band scope)
    const int N = 2048, HOP = 4096;
    if (rmBuf.size() != (size_t)(2 * N))
    {
        rmBuf.assign(2 * N, 0.0f);
        rmWin.resize(N);
        rmRe.resize(N);
        rmIm.resize(N);
        double sum = 0.0;
        for (int i = 0; i < N; i++)
        {
            const double x = 2.0 * RS_PI * i / N;
            rmWin[i] = (float)(0.35875 - 0.48829 * cos(x) + 0.14128 * cos(2 * x) - 0.01168 * cos(3 * x));
            sum += rmWin[i];
        }
        rmNorm = (float)(20.0 * log10(sum));
        rmFill = rmNew = 0;
    }
    for (int k = 0; k < n; k++)
    {
        if (rmFill == N)
        {
            memmove(rmBuf.data(), rmBuf.data() + 2, sizeof(float) * 2 * (N - 1));
            rmFill = N - 1;
        }
        rmBuf[2 * rmFill] = iq[2 * k];
        rmBuf[2 * rmFill + 1] = mirror ? -iq[2 * k + 1] : iq[2 * k + 1];
        rmFill++;
        if (rmFill < N || ++rmNew < HOP)
            continue;
        rmNew = 0;
        for (int i = 0; i < N; i++)
        {
            rmRe[i] = rmBuf[2 * i] * rmWin[i];
            rmIm[i] = rmBuf[2 * i + 1] * rmWin[i];
        }
        fft2048(rmRe, rmIm);
        QMutexLocker lock(&bs0Mutex);
        std::vector<float> &db = bs0Last.db;
        if (db.size() != (size_t)BS0_BINS)
            db.assign(BS0_BINS, -160.0f);
        for (int j = 0; j < N; j++)
        {
            const int b = (j + N / 2) % N;              // the lowest frequency first
            // the scale of the TRX band scope ("FPGA scale"): the noise density in a bin of 48 kHz / 4096
            // (11.72 Hz) at every rate - here 93.75 Hz bins with the Blackman-Harris noise bandwidth
            // (2.0 bins): - 10 lg(2.004 * 93.75 / 11.72) = -12.05 dB; the panorama adds 3 dB per rate
            // step to its labels (a tone of the TRX band scope is shown so too). The same scale as the
            // TRX: the noise floor of ATT Auto / Auto RF means the same.
            const float v = 10.0f * log10f(rmRe[b] * rmRe[b] + rmIm[b] * rmIm[b] + 1e-24f) - rmNorm - RXM_SCALE_DB;
            db[2 * j] = db[2 * j + 1] = v;
        }
        qint64 f;
        {
            QMutexLocker c(&ctrlMutex);
            f = rx0Freq;
        }
        bs0Last.mirrored = false;
        bs0Last.centerHz = mirror ? -f : f;
        bs0Last.rate = RXM_RATE_CODE;
        bs0Last.att = echoAtt;
        bs0Last.lna = false;
        bs0Last.no = ++bs0FrameNo;
        if (bs0Last.no == 0)
            bs0Last.no = ++bs0FrameNo;
        bs0Last.timeMs = monoMs();
        bs0Last.half = true;
        bs0Cache[RXM_RATE_CODE] = bs0Last;
        bs0Queue.push_back(bs0Last);
        while (bs0Queue.size() > BS0_QUEUE_MAX)
            bs0Queue.pop_front();
        stBs0Frames++;
    }
}

// SDR-Micron: 192 kHz -> 48 kHz for the receiver (DttSP): a low pass (Kaiser windowed sinc, 128
// taps, flat to 20 kHz, -90 dB from 28 kHz: no alias into the 48 kHz band of the audio), every 4th
// sample computed. Returns the samples written to out (I, Q).
int MicronTrx::rxModelDecimate(const float *iq, int n, float *out)
{
    const int TAPS = 128, D = 4;
    if (rdTaps.empty())
    {
        rdTaps.resize(TAPS);
        const double fc = 24000.0 / 192000.0;         // cut-off (half power) in cycles per sample
        const double beta = 9.0;
        double sum = 0.0;
        for (int i = 0; i < TAPS; i++)
        {
            const double m = i - (TAPS - 1) / 2.0;
            const double x = 2.0 * m / (TAPS - 1);
            const double w = besselI0(beta * sqrt(qMax(0.0, 1.0 - x * x))) / besselI0(beta);
            const double h = (m == 0.0) ? 2.0 * fc : sin(2.0 * RS_PI * fc * m) / (RS_PI * m);
            rdTaps[i] = (float)(h * w);
            sum += h * w;
        }
        for (int i = 0; i < TAPS; i++)
            rdTaps[i] = (float)(rdTaps[i] / sum);
        rdHist.assign(4 * TAPS, 0.0f);
        rdPos = 0;
        rdPhase = 0;
    }
    int k = 0;
    for (int s = 0; s < n; s++)
    {
        // the newest sample at rdPos (and a copy TAPS later: a straight read of TAPS samples)
        rdHist[2 * rdPos] = rdHist[2 * (rdPos + TAPS)] = iq[2 * s];
        rdHist[2 * rdPos + 1] = rdHist[2 * (rdPos + TAPS) + 1] = iq[2 * s + 1];
        rdPos = (rdPos + 1) % TAPS;
        if (++rdPhase < D)
            continue;
        rdPhase = 0;
        float yi = 0.0f, yq = 0.0f;
        const float *h = &rdHist[2 * rdPos];          // the oldest .. the newest
        for (int t = 0; t < TAPS; t++)
        {
            yi += rdTaps[t] * h[2 * t];
            yq += rdTaps[t] * h[2 * t + 1];
        }
        out[2 * k] = yi;
        out[2 * k + 1] = yq;
        k++;
    }
    return k;
}

// ---------------------------------------------------------------------------
// The remote mode (micron-server)
// ---------------------------------------------------------------------------

void MicronTrx::setRemote(const QString &host, int port, const QString &password)
{
    remoteHost = host;
    remotePort = port;
    remotePass = password;
    remoteReq = true;
}

void MicronTrx::clearRemote()
{
    if (remoteOn)
        closeRemote();
    remoteReq = false;
}

bool MicronTrx::openRemote(QString *info)
{
    if (remoteOn)
        return true;
    if (hDev)
        close();                        // the USB device first: the remote server instead
    if (!remote)
    {
        remote = new RemoteLink;
        remote->onAudio48 = [this](const float *x, int n) { remoteAudio(x, n); };
        remote->onScope = [this](const RemoteLink::Scope &sc) { remoteScope(sc); };
        remote->onWb = [this](const QByteArray &f) { emit remoteWb(f); };
        remote->onCommand = [this](const QString &n, const QStringList &a) { remoteCommand(n, a); };
        remote->onLost = [this](const QString &why) {
            running = false;
            if (devPtt.exchange(false))
                emit devicePttChanged(false);
            emit linkState(false, "Remote: the connection is lost (" + why + ")");
        };
    }
    // the state as at the first start of the device
    rx0Ring.reset();
    rx1Ring.reset();
    adcClip = false;
    remoteShownMs = 0;
    devPtt = false;
    remoteDevOk = true;
    resetResampler();
    remoteSavedMargin = rxMarginSmp.load();
    rxMarginSmp = qMax(remoteSavedMargin, 6000);       // 125 ms: the network jitter
    {
        QMutexLocker lock(&ctrlMutex);
        memset(ctrl, 0, sizeof(ctrl));
        memcpy(ctrl, PREAMBLE, 8);
        memcpy(ctrl + 8, "UCP", 3);
        gotDefaults = true;             // no device defaults: our UCP goes to the server
    }
    for (QString &s : remoteSent)
        s.clear();
    echoBs0Freq = 0;
    echoBs0Rate = -1;
    echoAtt = -1;
    echoLna = false;
    echoAttLna = -1;
    bs0SkipFrames = 0;
    {
        QMutexLocker lock(&remoteMtx);
        remoteErr.clear();
    }
    QString err;
    if (!remote->connectTo(remoteHost, remotePort, remotePass, &err))
    {
        rxMarginSmp = remoteSavedMargin;
        *info = "Remote: " + err;
        qWarning().noquote() << "MicronTrx:" << *info;
        return false;
    }
    {
        QMutexLocker lock(&ftMutex);
        hDev = (FT_HANDLE)this;         // "open" for the rest of the class (never given to FTDI)
    }
    running = true;
    streaming = true;
    remoteOn = true;
    RemoteDsp::send = [this](const QString &c) {
        if (remote && remoteOn)
            remote->send(c);
    };
    sendUcp();                          // the frequencies, the band scope, ATT / LNA
    remoteViewSent.clear();             // the view of the panorama at the next timer tick
    remotePrev.no = 0;
    devInfo = (remoteHost.contains("://") ? QString("Remote %1   %2").arg(remoteHost)
                                          : QString("Remote %1:%2   %3").arg(remoteHost).arg(remotePort))
                  .arg(remote->serverInfo());
    *info = devInfo;
    qDebug().noquote() << "MicronTrx: remote mode," << devInfo;
    return true;
}

// the control again (a viewer before): everything of ours to the server once more
void MicronTrx::remoteResync()
{
    if (!remoteOn || !remote)
        return;
    for (QString &s : remoteSent)
        s.clear();
    remoteViewSent.clear();
    sendUcp();
}

void MicronTrx::closeRemote()
{
    RemoteDsp::active = false;
    remoteOn = false;
    running = false;
    streaming = false;
    if (remote)
        remote->disconnectNow();
    {
        QMutexLocker lock(&ftMutex);
        hDev = 0;
    }
    rxMarginSmp = remoteSavedMargin;
    adcClip = false;
    if (devPtt.exchange(false))
        emit devicePttChanged(false);
    qDebug() << "MicronTrx: remote connection closed";
}

// Our packets to the "device": the UCP fields the server knows become its commands
void MicronTrx::remoteWrite(const unsigned char *data, int len)
{
    if (!remote)
        return;
    int pos = 0;
    QString out;
    while (len - pos >= 11)
    {
        const unsigned char *p = data + pos;
        if (memcmp(p, PREAMBLE, 8) != 0)
        {
            pos++;
            continue;
        }
        const int size = packetSize(p + 8);
        if (size == 0 || pos + size > len)
            break;
        if (!memcmp(p + 8, "UCP", 3))
        {
            auto be32 = [p](int o) { return (quint32)p[o] << 24 | (quint32)p[o + 1] << 16 | (quint32)p[o + 2] << 8 | p[o + 3]; };
            // the PTT after the TX frequency and the level; the CW key (TONE in CW) after the PTT
            // when it goes on, before it when it goes off (the key up first)
            const bool ptt = p[UCP_PTT] != 0;
            const QString c[8] = {
                QString("micron_rx:%1;").arg(be32(UCP_RX0_FREQ)),
                QString("micron_bs0:%1,%2,%3;").arg(be32(UCP_BS0_FREQ)).arg(p[UCP_BS0_RATE]).arg(p[UCP_BS0_PERIOD]),
                QString("micron_att:%1;").arg(p[UCP_ATT]),
                QString("micron_lna:%1;").arg(p[UCP_LNA] ? "true" : "false"),
                QString("micron_tx:%1;").arg(be32(UCP_TX0_FREQ)),
                QString("micron_drive:%1;").arg(p[UCP_TX_LEVEL]),
                QString("trx:0,%1;").arg(ptt ? "true" : "false"),
                QString("cw_key:%1;").arg(p[UCP_CW_MODE] && p[UCP_CW_KEY] ? "true" : "false")
            };
            static const int onOrder[8] = { 0, 1, 2, 3, 4, 5, 6, 7 };
            static const int offOrder[8] = { 0, 1, 2, 3, 4, 5, 7, 6 };
            for (int k = 0; k < 8; k++)
            {
                const int i = ptt ? onOrder[k] : offOrder[k];
                if (c[i] != remoteSent[i])
                {
                    remoteSent[i] = c[i];
                    out += c[i];
                }
            }
        }
        pos += size;
    }
    if (!out.isEmpty())
        remote->send(out);
}

// the link thread: 48 kHz audio of the server's receiver -> the RX0 ring (both channels: the
// DspUnit passes it through), as if the device had sent it
void MicronTrx::remoteAudio(const float *x, int n)
{
    if (!remoteOn)
        return;
    if (rx0Ring.freeSpace() < (unsigned)n)
    {
        stRingFull++;
        return;
    }
    for (int i = 0; i < n; i++)
        rx0Ring.push(x[i], x[i]);
    totalIn += n;
    lastArrivalUs = nowUs();
    stRx0Packets++;

    // the transmitter: as many TX samples as the server has just made RX samples (its clock),
    // from the TX ring (writeTx: the WDSP output at the device rate). The WDSP TXA of the program
    // runs in USB in the remote mode: its real part (Q of the ring, see AudioCallback) is the
    // processed audio of the pass band - that goes to the server, which modulates it.
    if (txActive && !cwMode)
    {
        if (remoteTxPrefill && txRing.available() >= (unsigned)TX_TARGET)
            remoteTxPrefill = false;
        std::vector<float> bi((size_t)n, 0.0f), bq((size_t)n, 0.0f), a((size_t)n, 0.0f);
        bool have = false;
        if (!remoteTxPrefill)
        {
            if (txRing.available() >= (unsigned)n)
            {
                txRing.pop(bi.data(), bq.data(), (unsigned)n);
                have = true;
            }
            else
            {
                remoteTxPrefill = true;         // underrun: silence, then the target again
                remoteTxUnder++;
            }
        }
        if (have)
        {
            // the processed audio out of the WDSP output (wI = Q of the ring, wQ = -I), by the
            // mode of the transmitter (SDRMODE numbers): SSB / DIG / FreeDV - the real part
            // (USB and LSB alike); AM / SAM - the real part without the carrier (a 20 Hz high
            // pass), / (1 - carrier); FM - the frequency (the phase step) / 5 kHz (TxChain's
            // deviation); DSB - the real part
            const int m = RemoteDsp::txMode.load();
            const double c = qBound(0.0, (double)RemoteDsp::txCarrier.load(), 0.95);
            const double hp = 2.0 * 3.14159265358979 * 20.0 / 48000.0;
            for (int i = 0; i < n; i++)
            {
                const double wi = bq[i], wq = -bi[i];
                double y;
                if (m == 6 || m == 10)          // AM, SAM
                {
                    remoteTxDc += (wi - remoteTxDc) * hp;
                    y = (wi - remoteTxDc) / (1.0 - c);
                }
                else if (m == 5)                // FMN
                {
                    const double ph = std::atan2(wq, wi);
                    double d = ph - remoteTxPh;
                    if (d > 3.14159265358979) d -= 2.0 * 3.14159265358979;
                    if (d < -3.14159265358979) d += 2.0 * 3.14159265358979;
                    remoteTxPh = ph;
                    y = (wi * wi + wq * wq > 1e-8) ? d * 48000.0 / (2.0 * 3.14159265358979 * 5000.0) : 0.0;
                }
                else
                    y = wi;
                a[i] = (float)y;
            }
        }
        remote->sendMic48(a.data(), n);
    }
    else
    {
        if (!remoteTxPrefill)
        {
            remoteTxPrefill = true;
            remote->resetMic();
        }
        remoteTxDc = remoteTxPh = 0.0;
        if (txRing.available())
            txRing.skip(txRing.available());
    }
}

void MicronTrx::setRemoteScopeMs(int ms)
{
    // protocol 3.0: the server sends 10 frames a second to every client, shown at 20 (kept for
    // the settings only)
    remoteScopeMs = qBound(25, ms, 1000);
}

void MicronTrx::setRemoteQuality(int q)
{
    remoteQuality = qBound(0, q, 2);
    remoteViewSent.clear();             // the next view goes out with it
}

void MicronTrx::setRemoteView(double centerHz, double spanHz, int pixels)
{
    if (!remoteOn || !remote || spanHz <= 0 || pixels <= 0)
        return;
    // the screen and 15 % on each side (a pan or a zoom has data at once): Low 512 points on the
    // screen (stretched by remoteScope, cubic), Med one per pixel (at most 1575), High 2048;
    // 15 frames a second for every quality (the server)
    const int q = remoteQuality;
    const double m = 0.15 * spanHz;
    const qint64 left = qRound64(centerHz - spanHz / 2 - m), right = qRound64(centerHz + spanHz / 2 + m);
    const int scr = q == 0 ? 512 : (q == 2 ? 2048 : qMin(pixels, 1575));
    const int pts = qBound(16, qRound(scr * 1.3), 4096);
    // the codes near the noise in 2 dB steps (q = 3): the noise packs well, no visible difference
    const QString s = QString("micron_scope_view:%1,%2,%3,%4,3;").arg(left).arg(right).arg(pts).arg(q == 0 ? 100 : 50);
    if (s == remoteViewSent)
        return;
    const qint64 now = monoMs();
    if (now - remoteViewAt < 100)
        return;                         // at most 10 a second while the view moves
    remoteViewAt = now;
    remoteViewSent = s;
    remote->send(s);
}

// the link thread: a band scope frame of the server (protocol 3.0): the window of our view, one
// point per pixel -> the 4096 bins of the band scope (the bins out of the window keep their last
// value; they are not on the screen) -> the panorama at 20 frames a second: 10 frames a second
// (Low): first the frame between the last one and this (the mean in dB), this one 50 ms later
// (Bs0Frame::dueMs); 20 frames a second (Med / High): each as it comes. The waterfall gets a
// line from each.
void MicronTrx::remoteScope(const RemoteLink::Scope &sc)
{
    if (sc.rate < 0 || sc.rate >= BS0_RATES || sc.points < 2)
        return;
    if (sc.att != echoAtt || sc.lna != echoLna)
    {
        echoAtt = sc.att;
        echoLna = sc.lna;
        echoAttLna = (sc.att & 0xFF) | (sc.lna ? 0x100 : 0);
        echoAttMs = monoMs();
    }
    echoBs0Freq = sc.centre;
    echoBs0Rate = sc.rate;
    const float offsetDb = 6.0f - 171.3f;
    const double span = (double)bs0SpanHz(sc.rate);
    const double binHz = span / BS0_BINS, bsLeft = (double)sc.centre - span / 2.0;
    Bs0Frame cur;
    {
        QMutexLocker lock(&bs0Mutex);
        const Bs0Frame &old = bs0Cache[sc.rate];
        if (old.no != 0 && old.centerHz == sc.centre && old.db.size() == (size_t)BS0_BINS)
            cur.db = old.db;
        else
            cur.db.assign(BS0_BINS, sc.floorU / 24.0f + offsetDb);
    }
    // the bins in the window: interpolated between the points (in dB, cubic - Catmull-Rom - kept
    // within the 4 nearest points: no ringing around a signal)
    const int n = sc.points;
    const int k0 = qMax(0, (int)std::floor((sc.left - bsLeft) / binHz));
    const int k1 = qMin(BS0_BINS - 1, (int)std::ceil((sc.left + n * sc.step - bsLeft) / binHz));
    for (int k = k0; k <= k1; k++)
    {
        const double x = (bsLeft + (k + 0.5) * binHz - sc.left) / sc.step - 0.5;
        if (x < -0.5 || x > n - 0.5)
            continue;
        const int i = qBound(0, (int)std::floor(x), n - 2);
        const float t = (float)qBound(0.0, x - i, 1.0);
        const float p0 = sc.level(qMax(0, i - 1)), p1 = sc.level(i), p2 = sc.level(i + 1), p3 = sc.level(qMin(n - 1, i + 2));
        float y = p1 + 0.5f * t * (p2 - p0 + t * (2 * p0 - 5 * p1 + 4 * p2 - p3 + t * (3 * (p1 - p2) + p3 - p0)));
        y = qBound(qMin(qMin(p0, p1), qMin(p2, p3)), y, qMax(qMax(p0, p1), qMax(p2, p3)));
        cur.db[k] = y / 24.0f + offsetDb;
    }
    cur.mirrored = false;
    cur.centerHz = sc.centre;
    cur.rate = sc.rate;
    cur.att = sc.att;
    cur.lna = sc.lna;
    cur.half = false;
    const qint64 now = monoMs();
    const qint64 half = qMax(20, (sc.periodMs > 0 ? sc.periodMs : 100) / 2);
    // v402: the period the panorama shows them at (its waterfall speed and time scale)
    remoteShownMs = (sc.periodMs > 0 && sc.periodMs <= 70) ? sc.periodMs : (int)half;
    QMutexLocker lock(&bs0Mutex);
    auto push = [&](Bs0Frame &f, qint64 due) {
        f.no = ++bs0FrameNo;
        if (f.no == 0)
            f.no = ++bs0FrameNo;
        f.timeMs = now;
        f.dueMs = due;
        bs0Queue.push_back(f);
        while (bs0Queue.size() > BS0_QUEUE_MAX)
            bs0Queue.pop_front();
    };
    if (sc.periodMs > 0 && sc.periodMs <= 70)
    {
        push(cur, now);                 // 15 / 20 real frames a second: nothing to interpolate
        remotePrev = Bs0Frame();
        bs0Last = cur;
        bs0Cache[sc.rate] = cur;
        stBs0Frames++;
        return;
    }
    Bs0Frame mid = cur;
    if (remotePrev.no != 0 && remotePrev.centerHz == cur.centerHz && remotePrev.rate == cur.rate &&
        remotePrev.att == cur.att && remotePrev.lna == cur.lna && remotePrev.db.size() == cur.db.size())
        for (int k = 0; k < BS0_BINS; k++)
            mid.db[k] = 0.5f * (remotePrev.db[k] + cur.db[k]);
    push(mid, now);
    push(cur, now + half);
    bs0Last = cur;
    bs0Cache[sc.rate] = cur;
    remotePrev = cur;
    stBs0Frames++;
}

// the link thread: the messages of the server
void MicronTrx::remoteCommand(const QString &name, const QStringList &a)
{
    auto flag = [&a](int i) { return a.value(i).toLower() == "true"; };
    const bool viewer = remote && remote->isViewer();
    if (viewer && (name == "vfo" || name == "modulation" || name == "rx_filter_band" || name == "micron_att" ||
                   name == "micron_lna"))
    {
        emit remoteFollow(name, a);     // a viewer shows what the controller tunes
        return;
    }
    if (name == "rx_level")
    {
        const float v = a.value(1).toFloat();
        RemoteDsp::level = v;
        const float avg = RemoteDsp::levelAvg.load();
        RemoteDsp::levelAvg = avg < -199.0f ? v : 0.7f * avg + 0.3f * v;
    }
    else if (name == "adc_clip")
        adcClip = flag(0);
    else if (name == "cal")
        remoteCalDb = a.value(0).toFloat();     // the calibration of the server: S-meter dB, frequency Hz
    else if (name == "tx_state" && !viewer)     // (the controller's transmission is not ours)
    {
        const bool ptt = flag(0);
        if (devPtt.exchange(ptt) != ptt)
            emit devicePttChanged(ptt);
    }
    else if (name == "tx_power")
    {
        const float w = a.value(0).toFloat();
        outPwrRaw = w < 12.7f ? (0x80 | qBound(0, qRound(w * 10.0f), 127)) : qBound(0, qRound(w), 127);
    }
    else if (name == "tx_swr")
        swrRaw = qBound(10, qRound(a.value(0).toFloat() * 10.0f), 99);
    else if (name == "cw_macros_busy")
        emit remoteCwBusy(flag(0));
    else if (name.startsWith("ftx_tx") && !viewer)
        emit remoteFtx(name, a);        // the FTX transmitter of the server
    else if (name == "trx" && !flag(1))
    {
        // the server ended the transmission (its watchdog, no right to transmit, ...) while
        // the program still holds the PTT: the program lets it go too
        bool ptt;
        {
            QMutexLocker lock(&ctrlMutex);
            ptt = pcPtt;
        }
        if (ptt)
        {
            QString why;
            {
                QMutexLocker lock(&remoteMtx);
                why = monoMs() - remoteErrMs < 3000 ? remoteErr : QString("the server ended the transmission");
            }
            qWarning().noquote() << "MicronTrx: remote TX off:" << why;
            emit remoteTxOff(why);
        }
    }
    else if (name == "micron_wb")
    {
        // v398: the WB of the server is ours / no longer ours (another client took it, closed)
        const bool on = a.value(0) == "on";
        emit remoteWbState(on, on ? QString() : QStringList(a.mid(1)).join(","));
    }
    else if (name == "device_state")
    {
        remoteDevOk = flag(0);
        if (!remoteDevOk)
            qWarning() << "MicronTrx: remote: the transceiver of the server is not connected";
    }
    else if (name == "error")
    {
        QMutexLocker lock(&remoteMtx);
        remoteErr = a.join(",");
        remoteErrMs = monoMs();
        qWarning().noquote() << "MicronTrx: remote error:" << remoteErr;
        if (remoteErr.startsWith("cw_macros"))
            emit remoteCwBusy(false);   // refused (not CW, no right to transmit): the panel free
        if (remoteErr.startsWith("ftx_tx") || remoteErr.startsWith("FTX TX"))
            emit remoteFtx("ftx_txerr", QStringList() << remoteErr);
        // v398: the WB refused (a viewer, an older server without it: "unknown command")
        if (remoteErr.startsWith("micron_wb") || remoteErr.contains("'micron_wb"))
            emit remoteWbState(false, remoteErr.contains("unknown command")
                                          ? QString("the server has no WB (an older micron-server)") : remoteErr);
    }
}

QString MicronTrx::remoteStatus() const
{
    if (!remoteOn || !remote)
        return QString();
    // the data rates and the round trip: the meter of the bottom bar
    QString host = remoteHost;
    host.remove("wss://").remove("ws://");      // a station at the relay: micronsdr.com/N7DDC
    QString s = QString("Remote %1   %2").arg(host).arg(remote->serverInfo());
    s += "   " + remote->roleText();
    if (!remoteDevOk)
        s += "   (the transceiver of the server is OFF)";
    QMutexLocker lock(&remoteMtx);
    if (!remoteErr.isEmpty() && monoMs() - remoteErrMs < 5000)
        s += "   " + remoteErr;
    return s;
}
