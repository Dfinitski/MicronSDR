/*
 * StatusBar - the bottom bar of the main window (as in the newer ExpertSDR):
 * window size, CPU load of the program, the network meter of the remote mode (the data rates
 * from / to micron-server, the round trip), UTC time in the middle, local date
 * and time right.
 */
#ifndef MICRON_STATUSBAR_H
#define MICRON_STATUSBAR_H

#include <QWidget>

class QLabel;
class QHBoxLayout;
class NetMeter;

class MicronStatusBar : public QWidget
{
public:
    explicit MicronStatusBar(QWidget *parent = 0);
    void setWindowSize(int w, int h);   // "1285x796"
    void tick();                        // once a second: clocks and the CPU load
    void addTool(QWidget *w);           // a button after the CPU load (left to right)
    // the remote mode: the rates in bytes / s (once a second), rtt ms (-1 not known); off: hidden
    void setNet(bool on, int rxBytesPerSec = 0, int txBytesPerSec = 0, int rttMs = -1);
private:
    QLabel *lbSize, *lbCpuIcon, *lbCpu, *lbUtc, *lbLocal;
    NetMeter *net;
    QHBoxLayout *hl;
    int nTools;
    qint64 lastWallMs;
    qint64 lastClockSec;
    qint64 lastCpu100ns;                // process CPU time (kernel + user)
    int    cpuCount;
    static qint64 processCpu100ns();
    void netGap(int px);                // v334: the gap after the network meter
};

#endif
