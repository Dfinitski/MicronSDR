/*
 * RemoteDsp - the remote mode (micron-server): what the receiver DSP of the program needs to know.
 * The server runs the receiver (QRxChain: filter, AGC, demodulation) and sends the audio; the
 * DspUnit of the receiver then passes that audio through (volume only) and sends its settings
 * (demodulation, filter, AGC) to the server instead of its own QRxChain. The S-meter value comes
 * from the server (rx_level: QRxChain::signalStrength there).
 *
 * Set by MicronTrx (the remote connection) and the main window; read by DspUnit (any thread).
 */
#ifndef REMOTEDSP_H
#define REMOTEDSP_H

#include <atomic>
#include <functional>
#include <QString>

namespace RemoteDsp {
extern std::atomic<bool> active;            // the program works with a remote server now
extern std::atomic<void *> owner;           // the DspUnit of the receiver (pDsp)
extern std::atomic<float> level;            // rx_level of the server, dB (the S-meter scale)
extern std::atomic<float> levelAvg;
extern std::function<void(const QString &)> send;   // commands to the server; set while not active
// the transmitter (the TX DspUnit): its mode (SDRMODE) and AM carrier - MicronTrx takes the
// processed audio back out of the WDSP output by them (the WDSP keeps its own mode)
extern std::atomic<int> txMode;
extern std::atomic<float> txCarrier;
}

#endif
