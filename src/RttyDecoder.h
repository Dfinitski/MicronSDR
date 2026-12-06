/*
 * RttyDecoder - the RTTY decoder thread (button RTD): the receiver audio (48 kHz, after the DSP,
 * before the volume) from the audio thread into a ring, decoded here by DeepRttyDecoder (the
 * DeepRTTY neural network, ONNX Runtime: onnxruntime.dll, deeprtty.onnx, deeprtty.onnx.json next
 * to the program, loaded the first time it is on); the text and the state go out as signals.
 */
#ifndef RTTYDECODER_H
#define RTTYDECODER_H

#include <QThread>
#include <QString>
#include <atomic>
#include <vector>

class RttyDecoder : public QThread
{
    Q_OBJECT
public:
    RttyDecoder(QObject *parent = 0);
    ~RttyDecoder();

    void setActive(bool on);
    bool isActive() const { return active.load(); }
    void setCentre(float hz) { centreSet.store(hz); }   // the RTTY centre, audio Hz
    void setInvert(bool on) { invertSet.store(on); }    // mark above space (USB; REV)
    void setUsos(bool on) { usosSet.store(on); }
    void reset() { resetReq.store(true); }

    // audio thread: the receiver audio, 48 kHz
    void audio(const float *x, unsigned long n);

signals:
    void text(QString s);                               // new characters ('\n': CR / LF)
    void provisional(QString s);                        // the last second (may change)
    void error(QString e);                              // DeepRTTY could not be started
    void state(float centreHz, float levelDb);          // the centre in use, the level

protected:
    void run() override;

private:
    std::atomic<bool> active, quit, resetReq, invertSet, usosSet;
    std::atomic<float> centreSet;
    std::vector<float> ring;
    size_t mask;
    std::atomic<size_t> wr, rd;
};

#endif // RTTYDECODER_H
