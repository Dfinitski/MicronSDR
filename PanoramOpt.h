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
 * You should have received a copy of the GNU General Public License
 * along with GNU Radio; see the file COPYING.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street,
 * Boston, MA 02110-1301, USA.
 *
 *
 * Copyright (C) 2012 Valery Mikhaylovsky
 * The authors can be reached by email at maksimus1210@gmail.com
 */

#ifndef PANORAMOPT_H
#define PANORAMOPT_H

#include <QtGui>
#include <QWidget>
#include "ui_PanoramOpt.h"
#include "SmeterGUI/ColorWgt.h"
#include "PanoramOpt.h"
#include "PanaramDefines.h"

class PanoramOpt : public QWidget
{
    Q_OBJECT

    QTimer TimerWait;
    bool IsEnableChangedStyle;
    QTimer TimerWaitStyle;
    bool IsEnableWaitStyle;
    double Zoom;
    double ZoomPos;

private slots:
    void ChangeStyle(int Type);
    void StyleChange(int i);
    void StyleChange(QColor i);
    void EnableChangedStyle();
    void EnableChangedWaitStyle();

public slots:
	void setZoom(double val);
	void setZoomPos(double val);

public:
    PanoramOpt(QWidget *parent = 0);
    ~PanoramOpt();

    // Panorama background pictures: <exe folder>/Resources/*.jpg|*.jpeg|*.png|*.bmp,
    // sorted by name, only the first BG_MAX_FILES files are looked at.
    // bgFiles[i] is the full path of the picture shown as item i of comboBox_3.
    // pictures smaller than BG_MIN_W x BG_MIN_H are skipped (would look blurred when stretched);
    // v375: 1280 x 540 (was 2560 x 1080: the user's pictures of 1584 x 672 were skipped); 20 files
    enum { BG_MAX_FILES = 20, BG_MIN_W = 1280, BG_MIN_H = 540 };
    QStringList bgFiles;
    void scanBackgrounds();

    void readSettings(QSettings *pSettings);
    void writeSettings(QSettings *pSettings);
    double getZoom();
    double getZoomPos();

    ColorWgt *pColorGradTop;
    ColorWgt *pColorGradBot;
    ColorWgt *pColorGradBack;
    ColorWgt *pColorSolidBack;
    ColorWgt *pColorLineLines;
    ColorWgt *pColorLineSpectrum;
    ColorWgt *pColorLineBack;
    ColorWgt *pColorSolidLineBack;
    ColorWgt *pColorWFgrad;
    ColorWgt *pColorFilter1;
    ColorWgt *pColorFilter2;
    ColorWgt *pColorBandFilter1;
    ColorWgt *pColorBandFilter2;
    ColorWgt *pColorPitch1;
    ColorWgt *pColorPitch2;
    Ui::PanoramOptClass ui;
    QComboBox *cbWfSpeed;
    // the waterfall filter: 0 Off (linear), 1 B-spline (soft), 2 Catmull-Rom (sharp) - see
    // Panarama::initializeGL
    QComboBox *cbWfFilter;
    // the remote mode (micron-server): the panorama quality, 15 frames/s: Low 512 points on the
    // screen, Med a point per pixel, High 2048 points on the screen; changed at once
    QComboBox *cbRemoteQuality;
    // Leveling -> Auto ATT: the noise floor the automatic attenuator holds, and its hysteresis
    QSpinBox *sbAutoAttTarget;  // dB of the panorama scale (without the ATT / LNA compensation)
    QLabel   *lbAutoAttScale;   // ATT / LNA compensation on: where the target is on the scale now
    QSpinBox *sbAutoAttHyst;    // dB, 0..5
    QCheckBox *chbHamOnly;      // band plan: amateur bands only
    // waterfall: Brightness and Contrast remembered per palette
    int wfPalBright[8], wfPalContrast[8];
    int wfPalPrev;                  // palette the spin boxes belong to, -1 = none yet
    // every palette has its own spectrum colours: the line colour, the fill colour and their
    // transparency sliders go with the palette - chosen: applied; changed while it is chosen:
    // remembered for it (at the next palette change and when the settings are saved)
    struct PalColors { QColor line, fill; int lineA, fillA; bool valid; };
    PalColors palCol[8];
    void palColorsSave(int pal);    // the current colours -> the palette's set
    void palColorsApply(int pal);   // the palette's set -> the colour buttons and sliders
    QComboBox *cbWheelSpeed;    // mouse wheel: x4 x2 x1 /2 /4 of the Step
    // 3D panorama (the 3D button): its look - 0 Terrain (deskHPSDR), 1 Stacked (AetherSDR 3DSS);
    // Stacked: 3D gain 0..100 (the colour gamma), 3D floor dB (added to the noise), 3D span %
    QComboBox *cb3dStyle;
    QSpinBox  *sb3dGain, *sb3dFloor, *sb3dSpan;
    QComboBox *cbBandPlanStyle; // band plan look: 0 = Soft, 1 = Contour (as SDR++)
    QCheckBox *chbBandPlan;     // band plan strip at the top of the panorama       // waterfall line height: Slow / Normal / Fast = 1 / 2 / 3 px
    QColor ColorGradTop;
    QColor ColorGradBot;
    QColor ColorGradBack;
    QColor ColorLineLines;
    QColor ColorLineSpectrum;
    QColor ColorLineBack;
    QColor ColorWFgrad;
    QColor ColorFilter;
    int PanType;
    int TrancpSpectrumLine;
    int TrancpSpectrum;
    int WfMode;
    int BackgroundType;
    int ImgBackgroundType;
    int TrancpGradTop;
    int TrancpGradBot;
    int TrancpFilter;
    PAN_OPTION PanOption;
    QVariant Setting;

signals:
	void ChangeSettings();
	void SignalChangeStyle(int i);
};

#endif // PANORAMOPT_H
