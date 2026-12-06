/*
 * This file is part of MicronSDR, a modified version of ExpertSDR (GPL v3 or later).
 *
 * PsWindow - the PureSignal window (right click on PS -> "PureSignal window"): the controls of
 * PsUnit / WDSP calcc and what they see, for setting up and for studying the process.
 *
 *   controls: PS on, 2 TONE, the mode (Auto: calculating again and again / Single: one
 *     calculation, then kept), Calibrate, Reset, Save / Load the correction of the band
 *     (~/MicronSDR/PureSignal/<band>.ps), "load the saved correction on a band change", the PS
 *     attenuator (automatic / fixed), the delay D (searched / by hand) and Search;
 *   state: PsUnit + calcc (state, feedback level, correcting), the feedback and TX peaks,
 *     packets used / skipped / CLIP, the IQ convention, the residual of the delay search, the raw
 *     calcc info[0..15];
 *   AM/AM: the measured output amplitude against the input (grey dots, both normalized: 1 = the
 *     HW peak / the output at it), the predistortion (blue: the amplitude sent for the amplitude
 *     wanted) and the prediction of the PA with it (green: should lie on the diagonal);
 *   AM/PM: the phase of the output against the input (grey), the phase of the predistortion
 *     (blue) and the sum (green: should be flat) - degrees, 0 = small signals;
 *   spectrum: the feedback (yellow) and the signal sent (grey) of the last 8192 aligned samples,
 *     each normalized to its peak: the intermodulation before / after the correction.
 * The data of AM/AM and AM/PM are those of the last calculation (calcc GetPSDisp).
 */
#ifndef PSWINDOW_H
#define PSWINDOW_H

#include <QWidget>
#include <QVector>
#include <QPointF>
#include <QColor>
#include <functional>

class PsUnit;
class QPushButton;
class QRadioButton;
class QCheckBox;
class QSpinBox;
class QDoubleSpinBox;
class QLabel;
class QTimer;

// a small plot: axes with a grid and labels, series of dots or lines
class PsPlot : public QWidget
{
    Q_OBJECT
public:
    struct Series { QVector<QPointF> pts; QColor col; bool dots; QString name; };
    explicit PsPlot(QWidget *parent = 0);
    void setAxes(const QString &title, const QString &xName, const QString &yName,
                 double x0, double x1, double y0, double y1, double xStep, double yStep);
    void setSeries(const QVector<Series> &s) { ser = s; update(); }
    void setNote(const QString &n) { note = n; update(); }
protected:
    void paintEvent(QPaintEvent *) override;
private:
    QString title, xn, yn, note;
    double xa = 0, xb = 1, ya = 0, yb = 1, xs = 0.1, ys = 0.1;
    QVector<Series> ser;
};

class PsWindow : public QWidget
{
    Q_OBJECT
public:
    // the main window gives these (GUI thread)
    struct Host {
        std::function<bool()> psOn;
        std::function<void(bool)> setPsOn;
        std::function<bool()> twoToneOn;
        std::function<void(bool)> setTwoTone;
        std::function<QString()> bandName;          // of the TX frequency (the file name)
        std::function<bool()> attAuto;
        std::function<int()> attDb;
        std::function<void(bool, int)> setAtt;
        std::function<bool()> autoLoad;
        std::function<void(bool)> setAutoLoad;
        std::function<bool()> transmitting;
    };
    PsWindow(PsUnit *ps, const Host &host, QWidget *parent = 0);
    static QString corrFile(const QString &band);   // ~/MicronSDR/PureSignal/<band>.ps

protected:
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;

private slots:
    void refresh();

private:
    PsUnit *ps;
    Host h;
    QTimer *timer;
    QPushButton *pbOn, *pb2Tone, *pbCal, *pbReset, *pbSave, *pbLoad, *pbSearch;
    QRadioButton *rbAuto, *rbSingle;
    QCheckBox *chbAutoLoad, *chbAttAuto;
    QSpinBox *sbAtt;
    QDoubleSpinBox *sbD;
    QLabel *lbState, *lbLevels, *lbDelay, *lbInfo, *lbFile;
    PsPlot *plAm, *plPm, *plSpec;
    bool updating = false;
    void updateControls();
    void updateCurves();
    void updateSpectrum();
};

#endif // PSWINDOW_H
