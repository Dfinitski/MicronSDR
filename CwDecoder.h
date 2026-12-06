/*
 * CwDecoder - the CW decoder thread (button CWD): the receiver audio (48 kHz, after the DSP,
 * before the volume) from the audio thread into a ring, decoded here (CwDecCore: ggmorse + a
 * squelch) every 40 ms; the text and the state go out as signals.
 */
#ifndef CWDECODER_H
#define CWDECODER_H

#include <QThread>
#include <QString>
#include <atomic>
#include <vector>

class CwDecoder : public QThread
{
    Q_OBJECT
public:
    CwDecoder(QObject *parent = 0);
    ~CwDecoder();

    void setActive(bool on);
    bool isActive() const { return active.load(); }
    void setPitch(float hz) { pitchSet.store(hz); }     // <= 0: found by itself
    void setSquelch(float db) { sqlSet.store(db); }
    void setType(int t) { typeSet.store(t); }           // CwDecCore::GGM ("SQL") / DFT / DEEP
    void setCwPitch(float hz) { cwPitchSet.store(hz); } // DFT: the tone to start from
    void reset() { resetReq.store(true); }

    // audio thread: the receiver audio, 48 kHz
    void audio(const float *x, unsigned long n);

signals:
    void text(QString s);                               // new characters
    void provisional(QString s);                        // DeepCW: the last second (may change)
    void typeError(int type, QString error);            // the type could not be started
    void state(float pitchHz, float wpm, float contrastDb, bool open);

protected:
    void run() override;

private:
    std::atomic<bool> active, quit, resetReq;
    std::atomic<float> pitchSet, sqlSet, cwPitchSet;
    std::atomic<int> typeSet;
    std::vector<float> ring;
    size_t mask;
    std::atomic<size_t> wr, rd;
};

#endif // CWDECODER_H
