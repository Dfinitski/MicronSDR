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
 * NrSettingsWindow - the settings of the noise reduction (v385): the right mouse button on the
 * NR button of the main window. A tab for each method (NNR, DFNNR, NR2, as the menu of the
 * button), opened on the tab of the chosen one; the controls as the NNR / DFNR / NR2 tabs of
 * AetherSDR's DSP settings. Every change goes out at once (changed); the main window applies it
 * and keeps it in Options.ini (global, NrSettings.h). The style: styles/nrsettings.qss.
 */
#ifndef NRSETTINGSWINDOW_H
#define NRSETTINGSWINDOW_H

#include <QWidget>
#include <functional>
#include "NrSettings.h"

class QTabWidget;
class QSlider;
class QLabel;
class QCheckBox;
class QButtonGroup;
class QRadioButton;
class QGridLayout;
class QVBoxLayout;

class NrSettingsWindow : public QWidget
{
    Q_OBJECT
public:
    // wdspExtras: libwdsp.dll has the NNR tuning and the NR2 noise fill (v385);
    // wdspMask: it has the NR2 mask controls (v386, AetherSDR's WDSP patches 34 / 35);
    // dfnrWhy: empty when DFNNR can run, else why not
    NrSettingsWindow(const NrParams &p, bool wdspExtras, bool wdspMask, const QString &dfnrWhy,
                     QWidget *parent);
    void showMethod(int method);        // NrParams::Method: that tab, the window up
    void selectMethod(int method);      // that tab (no tabChosen): the method changed elsewhere
    void setParams(const NrParams &p);  // the controls (no changed)
    const NrParams &params() const { return par; }

signals:
    void changed(const NrParams &p);
    // v387: the operator chose another tab (not selectMethod / showMethod): NrParams::Method;
    // the main window switches the active NR to it when NR is on
    void tabChosen(int method);

private:
    struct Row {
        QLabel *name;
        QSlider *slider;
        QLabel *value;
        double min, step;               // value = min + slider position x step
        std::function<double(const NrParams &)> get;
        std::function<void(NrParams &, double)> set;
        std::function<QString(double)> text;
    };
    QWidget *buildNnr();
    QWidget *buildDfnr();
    QWidget *buildNr2();
    QLabel *section(const QString &text, QWidget *parent);
    QRadioButton *radio(const QString &text, const QString &tip, QWidget *parent);
    QSlider *addRow(QGridLayout *g, int row, const QString &name, const QString &tip, double min,
                    double max, double step, std::function<double(const NrParams &)> get,
                    std::function<void(NrParams &, double)> set, std::function<QString(double)> text);
    QWidget *resetButton(int method);
    void refresh();                     // the controls from par
    void emitChanged();

    NrParams par;
    bool extras;
    bool maskOk;
    QList<QWidget *> thresholdRow;     // Voice Threshold: only the gain methods that use it
    void updateThreshold();
    bool updating = false;
    bool tabSilent = false;             // the tab is set by the program: no tabChosen
    QTabWidget *tabs;
    QList<Row> rows;
    QButtonGroup *bgModel, *bgGain, *bgNpe;
    QCheckBox *cbAe, *cbFill;
    QList<QWidget *> fillRows;          // dimmed while the noise fill is off
};

#endif
