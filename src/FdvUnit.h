/*
 * FdvUnit - FreeDV digital voice (mode FDV) for MicronSDR: the libfdv.dll wrapper.
 *
 * libfdv (fdv_api.h, built from WDSP_src/../FreeDV_src) does the work in its own thread:
 *   RADE V1 (rade_c + Opus FARGAN / LPCNet), 1600, 700D, 700E (codec2, libcodec2.dll).
 * Here: the library is loaded once; the audio thread hands the receiver audio / the
 * microphone to it and takes the decoded speech / the modem audio back (48 kHz).
 *
 * Threads: rx() / tx() from the audio thread only; the rest from the GUI thread.
 */
#ifndef FDVUNIT_H
#define FDVUNIT_H

#include <QString>
#include <atomic>

class FdvUnit
{
public:
    enum { RADE = 0, M1600 = 1, M700D = 2, M700E = 3, MODES = 4 };
    struct Status
    {
        int   mode;
        int   sync;
        float snrDb;
        float freqOffsetHz;
        int   rxUnderruns, txUnderruns;
        int   txActive;
        char  callsign[16];
        int   callsignSerial;
    };

    FdvUnit();
    ~FdvUnit();

    bool load();                            // libfdv.dll (+ libcodec2.dll); false: not available
    QString error() const { return err; }
    static const char *modeName(int m);

    void setMode(int m);                    // FdvUnit::RADE ..
    int  mode() const { return curMode; }
    void setCallsign(const QString &cs);    // RADE: sent at the end of each over (up to 8)
    // 1600 / 700D / 700E: the text message (up to 60 printable ASCII characters), sent over and
    // over during the transmission; the text received since the last call ('\n' between the
    // messages). libfdv 1.10 on (hasText): an older one has no text channel here
    void setText(const QString &t);
    void setTextMode(bool callsign);        // 1600 / 700D / 700E send: the callsign as FreeDV-GUI / the message
    QString readText();
    bool hasText() const;

    // the receiver: on while the receiver of RX1 is in FDV
    void setRxOn(bool on) { rxOn.store(on && obj, std::memory_order_release); }
    bool isRxOn() const { return rxOn.load(std::memory_order_acquire); }
    // audio thread: the receiver audio in, the decoded speech out (both channels)
    void rx(float *l, float *r, unsigned long n);

    // the transmitter
    void txStart();
    void txStop();                          // RADE: the EOO with the callsign follows
    bool txOn() const { return txActiveFlag.load(std::memory_order_acquire); }
    // audio thread: the microphone in l (r ignored), the modem audio out in l and r
    void tx(float *l, float *r, unsigned long n);

    bool status(Status *st);

private:
    struct Api;
    Api *api;
    void *obj;
    QString err;
    int curMode;
    QString callsign, text;
    bool textCall = false;
    std::atomic<bool> rxOn, txActiveFlag;
};

#endif // FDVUNIT_H
