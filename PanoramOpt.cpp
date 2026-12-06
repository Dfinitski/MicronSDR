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

#include "PanoramOpt.h"
#include <QGridLayout>
#include <QVBoxLayout>
#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QRegularExpression>
#include <QAbstractItemView>
#include <QCoreApplication>
#include "WfColorMaps.h"

// a grid in a group box: the margins and the spacing of the boxes of the .ui
static QGridLayout *boxGrid(QWidget *box)
{
	QGridLayout *g = new QGridLayout(box);
	g->setContentsMargins(10, 18, 10, 8);
	g->setHorizontalSpacing(8);
	g->setVerticalSpacing(5);
	return g;
}

// put a page widget into the layout of the place made for it (a widget of the Options page)
static void fillParent(QWidget *w, QWidget *parent)
{
	if(!parent)
		return;
	QLayout *l = parent->layout();
	if(!l)
	{
		l = new QVBoxLayout(parent);
		l->setContentsMargins(0, 0, 0, 0);
	}
	l->addWidget(w);
}

PanoramOpt::PanoramOpt(QWidget *parent)
    : QWidget(parent)
{
	ui.setupUi(this);
	fillParent(this, parent);

	ui.tabWidget1->setCurrentIndex(0);
	ui.stackedWidget->setCurrentIndex(0);

	// Waterfall palettes: Classic, Classic Green, AFM Hot (WfColorMaps.h); Gradient and Rainbow
	// removed (the panorama maps the list index i to waterfall mode i + 2)
	ui.cbWfMode->clear();
	for(int i = 0; i < WF_COLOR_MAP_COUNT; i++)
		ui.cbWfMode->addItem(WF_COLOR_MAPS[i].name);
	ui.cbWfMode->setMaxVisibleItems(ui.cbWfMode->count());

	scanBackgrounds();
	// the colour button page is for Gradient only (the .ui switches pages by index 0/1)
	// each palette keeps its own Brightness and Contrast: the values of the old one are kept, the
	// new one's are put into the spin boxes (the panorama then recolours the whole waterfall)
	for(int i = 0; i < 8; i++)
	{
		wfPalBright[i] = 15;
		wfPalContrast[i] = 30;
	}
	wfPalPrev = -1;
	for(int i = 0; i < 8; i++)
		palCol[i].valid = false;
	// Aether: the colours of the WB window of AetherSDR (its trace 0, 200, 255; the fill in the same
	// colour, transparent)
	for(int i = 0; i < WF_COLOR_MAP_COUNT && i < 8; i++)
		if(QString(WF_COLOR_MAPS[i].name) == "Aether")
			palCol[i] = PalColors{ QColor(0, 200, 255), QColor(0, 200, 255), 255, 70, true };
	connect(ui.cbWfMode, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this,
	        [this](int i) {
		ui.stackedWidget_2->setCurrentIndex(1);
		if(wfPalPrev >= 0 && wfPalPrev < 8)
		{
			wfPalBright[wfPalPrev] = ui.sbWfMinOffset->value();
			wfPalContrast[wfPalPrev] = ui.sbWfMaxOffset->value();
			palColorsSave(wfPalPrev);
		}
		if(i >= 0 && i < 8)
		{
			ui.sbWfMinOffset->setValue(wfPalBright[i]);
			ui.sbWfMaxOffset->setValue(wfPalContrast[i]);
			palColorsApply(i);
			wfPalPrev = i;
		}
	});
	ui.stackedWidget_2->setCurrentIndex(1);

	// Performance tab removed: the update rate is fixed at 60 fps (see Panarama::SetPowerComp).
	// "Sample averaging" there was not connected to anything.
	ui.tabWidget1->removeTab(ui.tabWidget1->indexOf(ui.tab_4));

	// FFT rate = the band scope frame period the device sends (UCP byte 41):
	// Slow / Normal / Fast = 100 / 50 / 25 ms; at the 48-192 kHz spans the device is slower.
	// The waterfall speed is the WR slider of the main window.
	QLabel *lbWfSpeed = new QLabel("FFT rate:", ui.tab_2);
	cbWfSpeed = new QComboBox(ui.tab_2);
	cbWfSpeed->addItems(QStringList() << "Slow (100 ms)" << "Normal (50 ms)" << "Fast (25 ms)");
	cbWfSpeed->setCurrentIndex(1);
	cbWfSpeed->setToolTip("Spectrum frames from the transceiver: 10 / 20 / 40 per second\n(at the 48 - 192 kHz spans the device is slower)\nThe waterfall speed is the WR slider of the main window");
	QLabel *lbRemoteQuality = new QLabel("Remote quality:", ui.tab_2);
	cbRemoteQuality = new QComboBox(ui.tab_2);
	cbRemoteQuality->addItems(QStringList() << "Low" << "Med" << "High");
	cbRemoteQuality->setCurrentIndex(0);
	{
		QGridLayout *g = static_cast<QGridLayout *>(ui.gbWaterfall->layout());
		g->addWidget(lbWfSpeed, 2, 0);
		g->addWidget(cbWfSpeed, 2, 1);
		g->addWidget(lbRemoteQuality, 3, 0);
		g->addWidget(cbRemoteQuality, 3, 1);
		// the filter: on row 1 (the colour of the removed Gradient palette, hidden, was there)
		QLabel *lbFilter = new QLabel("Smoothing:", ui.gbWaterfall);
		cbWfFilter = new QComboBox(ui.gbWaterfall);
		cbWfFilter->addItems(QStringList() << "Off" << "B-spline" << "Catmull-Rom");
		cbWfFilter->setCurrentIndex(0);
		cbWfFilter->setToolTip("How the waterfall is drawn between its points (zoomed in) and lines:\n"
		                       "Off: linear, as before\n"
		                       "B-spline: soft, calm noise, no steps\n"
		                       "Catmull-Rom: sharp, smooth edges without steps");
		g->addWidget(lbFilter, 1, 0);
		g->addWidget(cbWfFilter, 1, 1);
	}
	cbRemoteQuality->setToolTip("The panorama from micron-server (the remote mode), 15 frames/s:\nLow: 512 points on the screen (the least data)\n"
	                            "Med: a point per pixel\nHigh: 2048 points on the screen");

	// Band plan at the top of the panorama (BandPlan.h)
	chbBandPlan = new QCheckBox("Show", ui.gbBandPlan);
	chbBandPlan->setChecked(true);
	cbBandPlanStyle = new QComboBox(ui.gbBandPlan);
	cbBandPlanStyle->addItems(QStringList() << "Shade" << "Soft" << "Hard");
	cbBandPlanStyle->setToolTip("Shade: pure colours, transparent as the TX filter shade\nSoft: pastel colours\nHard: Soft colours over the grid (contrasty)");
	cbBandPlanStyle->setCurrentIndex(0);
	connect(chbBandPlan, &QCheckBox::toggled, cbBandPlanStyle, &QWidget::setEnabled);
	chbHamOnly = new QCheckBox("Ham only", ui.gbBandPlan);
	chbHamOnly->setChecked(false);
	connect(chbBandPlan, &QCheckBox::toggled, chbHamOnly, &QWidget::setEnabled);
	{
		QGridLayout *g = boxGrid(ui.gbBandPlan);
		g->addWidget(chbBandPlan, 0, 0);
		g->addWidget(cbBandPlanStyle, 0, 1);
		g->addWidget(chbHamOnly, 1, 0, 1, 2);
		g->setColumnStretch(1, 1);
		g->setRowStretch(2, 1);
	}
	// "Right click change Filter Freq" removed from the page (the widget stays hidden and keeps
	// its saved state); the rows below it move up into its place
	ui.chbChangeDDS->hide();
	// level offsets: the user's shift of the panorama levels (also set by dragging the dB scale)
	ui.sbSpMinOffset->setRange(0, 200);
	ui.sbSpMaxOffset->setRange(0, 200);
	// Auto: Min lvl offset = noise floor above the bottom of the panorama, Max lvl offset =
	// top of the panorama above the strongest signal on the screen
	ui.label_77->setText("Max lvl offset:");
	ui.label_78->setText("Min lvl offset:");
	ui.sbSpMaxOffset->setToolTip("Auto: distance from the strongest signal on the screen to the top of the panorama");
	ui.sbSpMinOffset->setToolTip("Auto: height of the noise floor above the bottom of the panorama");
	// the offsets the current mode does not use are greyed out: Auto - both work, Semi-auto -
	// the top is the stored level (Max lvl offset unused), Manual - both edges are stored
	auto levelModeUi = [this](int mode) {
		ui.sbSpMaxOffset->setEnabled(mode == 0);		// 0 Auto, 1 Semi-auto, 2 Manual
		ui.label_77->setEnabled(mode == 0);
		ui.sbSpMinOffset->setEnabled(mode != 2);
		ui.label_78->setEnabled(mode != 2);
	};
	connect(ui.cbAutoLevel, QOverload<int>::of(&QComboBox::currentIndexChanged), this, levelModeUi);
	levelModeUi(ui.cbAutoLevel->currentIndex());
	// Leveling: the panorama automatic (above) and the automatic attenuator (ATT menu -> Auto)
	ui.tabWidget1->setTabText(ui.tabWidget1->indexOf(ui.tab_3), "Leveling");
	{
		QGroupBox *g = new QGroupBox("Auto ATT", ui.tab_3);
		QLabel *l1 = new QLabel("Target:", g);
		sbAutoAttTarget = new QSpinBox(g);
		sbAutoAttTarget->setRange(-160, -40);
		sbAutoAttTarget->setSuffix(" dB");
		sbAutoAttTarget->setValue(-120);
		sbAutoAttTarget->setToolTip("ATT Auto: the noise floor at the ADC (after the attenuator) is held at this level.\n"
		                            "With the ATT / LNA compensation (Calibration) the scale shows the level at the\n"
		                            "antenna: the floor is drawn higher by the attenuation used - the line below shows\n"
		                            "where the target is on the scale now.");
		QLabel *l2 = new QLabel("Hysteresis:", g);
		sbAutoAttHyst = new QSpinBox(g);
		sbAutoAttHyst->setRange(0, 5);
		sbAutoAttHyst->setSuffix(" dB");
		sbAutoAttHyst->setValue(3);
		sbAutoAttHyst->setToolTip("ATT Auto: the attenuator starts moving when the noise floor is more than this\n"
		                          "away from the target, then goes until it is reached");
		lbAutoAttScale = new QLabel(g);
		lbAutoAttScale->setToolTip("ATT / LNA compensation on: the target on the panorama scale now\n"
		                           "(target + the attenuation used - the LNA gain)");
		QGridLayout *gl = boxGrid(g);
		gl->addWidget(l1, 0, 0);
		gl->addWidget(sbAutoAttTarget, 0, 1);
		gl->addWidget(l2, 1, 0);
		gl->addWidget(sbAutoAttHyst, 1, 1);
		gl->addWidget(lbAutoAttScale, 2, 0, 1, 2);
		gl->setColumnStretch(1, 1);
		gl->setRowStretch(3, 1);
		static_cast<QGridLayout *>(ui.tab_3->layout())->addWidget(g, 0, 2);
	}
	// waterfall (independent of the level mode): Brightness = black below the noise floor
	// (dB), Contrast = -(absolute power of the top colour), 0..100
	ui.label_74->setText("Brightness:");
	ui.label_76->setText("Contrast:");
	ui.sbWfMinOffset->setRange(-50, 50);
	ui.sbWfMaxOffset->setRange(0, 100);
	ui.sbWfMaxOffset->setSuffix("");
	ui.sbWfMinOffset->setToolTip("Waterfall brightness: black lies this many dB below the noise floor\n(follows the noise automatically). 0 = black on the noise, positive = brighter");
	ui.sbWfMaxOffset->setToolTip("Waterfall contrast 0..100: a signal of -Contrast dB (scale of the panorama)\nreaches the top colour, e.g. 30 = -30 dB. Higher = more contrast");
	// checked = left-handed: tuning with the right button, panning with the left one
	ui.chbSwapLeftRight->setText("Left-handed mouse (swap buttons)");
	ui.chbSwapLeftRight->setChecked(false);
	// "Averaging when changing DDS" removed from the page (always on); in its place the mouse
	// wheel speed: the Step times x4 .. /4
	ui.chbAverange->hide();
	ui.chbAverange->setChecked(true);
	{
		QLabel *l = new QLabel("Wheel speed:", ui.gbMouse);
		cbWheelSpeed = new QComboBox(ui.gbMouse);
		cbWheelSpeed->addItems(QStringList() << "x4" << "x2" << "x1" << "/2" << "/4");
		cbWheelSpeed->setCurrentIndex(2);
		cbWheelSpeed->setToolTip("Tuning step of the mouse wheel: the current Step times this");
		QGridLayout *g = static_cast<QGridLayout *>(ui.gbMouse->layout());
		g->addWidget(l, 4, 0);
		g->addWidget(cbWheelSpeed, 4, 1);
	}
	// 3D panorama: under the spectrum colours
	{
		QGroupBox *gb = new QGroupBox("3D panorama", ui.tab);
		QGridLayout *g = boxGrid(gb);
		cb3dStyle = new QComboBox(gb);
		cb3dStyle->addItems(QStringList() << "Terrain" << "Stacked");
		cb3dStyle->setCurrentIndex(1);
		cb3dStyle->setToolTip("Terrain: the spectrum history as a surface (deskHPSDR)\n"
		                      "Stacked: the last 96 spectra as curtains with light crests (AetherSDR)");
		auto spin = [gb](int lo, int hi, int val, const QString &suf, const QString &tip) {
			QSpinBox *s = new QSpinBox(gb);
			s->setRange(lo, hi);
			s->setValue(val);
			s->setSuffix(suf);
			s->setToolTip(tip);
			return s;
		};
		sb3dGain = spin(0, 100, 70, "", "Stacked: the colour of weak signals - 100: from the noise up, 0: only the strongest peaks");
		sb3dFloor = spin(-30, 30, -6, " dB", "Stacked: the base of the surface against the noise floor (negative: the noise stands higher)");
		sb3dSpan = spin(0, 100, 100, " %", "Stacked: the near rows wider than the screen - the empty corners beside the surface close");
		QLabel *l0 = new QLabel("Style:", gb), *l1 = new QLabel("Gain:", gb), *l2 = new QLabel("Floor:", gb), *l3 = new QLabel("Span:", gb);
		g->addWidget(l0, 0, 0);
		g->addWidget(cb3dStyle, 0, 1, 1, 3);
		g->addWidget(l1, 1, 0);
		g->addWidget(sb3dGain, 1, 1);
		g->addWidget(l2, 1, 2);
		g->addWidget(sb3dFloor, 1, 3);
		g->addWidget(l3, 2, 0);
		g->addWidget(sb3dSpan, 2, 1);
		g->setColumnStretch(1, 1);
		g->setColumnStretch(3, 1);
		auto stackedOnly = [=](int style) {
			for(QWidget *w : { (QWidget *)l1, (QWidget *)l2, (QWidget *)l3, (QWidget *)sb3dGain,
			                   (QWidget *)sb3dFloor, (QWidget *)sb3dSpan })
				w->setEnabled(style == 1);
		};
		connect(cb3dStyle, QOverload<int>::of(&QComboBox::currentIndexChanged), this, stackedOnly);
		stackedOnly(cb3dStyle->currentIndex());
		// the spectrum colours take two rows of the right column, the 3D box the third
		QGridLayout *tg = static_cast<QGridLayout *>(ui.tab->layout());
		tg->removeWidget(ui.groupBox);
		tg->addWidget(ui.groupBox, 0, 1, 2, 1);
		tg->addWidget(gb, 2, 1);
	}
	ui.stackedWidget_2->setCurrentIndex(0);
	// the colour of the Gradient palette (removed): the place is not shown
	ui.stackedWidget_2->hide();
	ui.stackedWidget_3->setCurrentIndex(0);
	ui.stackedWidget_4->setCurrentIndex(0);
	ui.stackedWidget_5->setCurrentIndex(0);
	PanOption.OffsetDbm = 0.0;
	PanOption.LenDbm = 50;
	PanOption.TypeCursor = CROSS;
	IsEnableChangedStyle = true;
	IsEnableWaitStyle = true;
	PanOption.RulePosY = 0.0f;
	PanOption.TRxMode = false;
	PanOption.GridOn = true;
	PanOption.StyleType = 0;
    PanOption.GridMoving = false;
    PanOption.GridSlowDown = false;
    PanOption.LevelSlowdown = 9800;
	PanOption.PanMode = ui.cbPanMode->currentIndex();
	PanOption.PanType = ui.cbPanType->currentIndex();
	PanOption.RigthClickChangeFilter = ui.chbChangeDDS->isChecked();
	PanOption.SwapLeftRigthButton = ui.chbSwapLeftRight->isChecked();
	pColorGradTop = new ColorWgt(ui.WdgGradTopColor);
	pColorGradBot = new ColorWgt(ui.WdgGradBotColor);
	pColorGradBack = new ColorWgt(ui.WdgGradBgrnColor);
	pColorSolidBack = new ColorWgt(ui.WdgGradBgrnColor_2);
	pColorLineLines = new ColorWgt(ui.WdgLineColor);
	pColorLineSpectrum = new ColorWgt(ui.WdgSpectrumColor);
	pColorLineBack = new ColorWgt(ui.WdgBackColor);
	pColorSolidLineBack = new ColorWgt(ui.WdgBackColor_2);
	pColorWFgrad = new ColorWgt(ui.WdgWfGradColor);
    pColorFilter1 = new ColorWgt(ui.WdgFilter1Color);
    pColorFilter2 = new ColorWgt(ui.WdgFilter2Color);
    pColorBandFilter1 = new ColorWgt(ui.WdgBand1Color);
    pColorBandFilter2 = new ColorWgt(ui.WdgBand2Color);
    pColorPitch1 = new ColorWgt(ui.WdgPitchColor1);
    pColorPitch2 = new ColorWgt(ui.WdgPitchColor2);
	pColorGradTop->resize(49, 24);
	pColorGradBot->resize(49, 24);
	pColorGradBack->resize(49, 24);
	pColorSolidBack->resize(49, 24);
	pColorLineLines->resize(49, 24);
	pColorLineSpectrum->resize(49, 24);
	pColorLineBack->resize(49, 24);
	pColorSolidLineBack->resize(49, 24);
	pColorWFgrad->resize(49, 24);
    pColorFilter1->resize(49, 24);
    pColorFilter2->resize(49, 24);
    pColorBandFilter1->resize(49, 24);
    pColorBandFilter2->resize(49, 24);
    pColorPitch1->resize(49, 24);
    pColorPitch2->resize(49, 24);

	pColorGradTop->setColor(QColor(0,255,162,255));
	pColorGradBot->setColor(QColor(32,107,73,255));
	pColorGradBack->setColor(QColor(88,0,0,255));
	pColorSolidBack->setColor(QColor(88,0,0,255));
	pColorLineLines->setColor(QColor(0,255,162,255));
	pColorLineSpectrum->setColor(QColor(32,107,73,255));
	pColorLineBack->setColor(QColor(88,0,0,255));
	pColorSolidLineBack->setColor(QColor(88,0,0,255));
	pColorWFgrad->setColor(QColor(0,213,255,255));
    pColorFilter1->setColor(Qt::red);
    pColorFilter2->setColor(QColor(31,182,220,180));
    pColorBandFilter1->setColor(QColor(120,120,120,180));
    pColorBandFilter2->setColor(QColor(100, 100, 120, 180));
    pColorPitch1->setColor(Qt::green);
    pColorPitch2->setColor(Qt::yellow);

	PanOption.ColorFilter1 = pColorFilter1->getColor();
	PanOption.ColorFilter2 = pColorFilter2->getColor();
	PanOption.ColorBand1 = pColorBandFilter1->getColor();
	PanOption.ColorBand2 = pColorBandFilter2->getColor();
	PanOption.ColorPitch1 = pColorPitch1->getColor();
	PanOption.ColorPitch2 = pColorPitch2->getColor();
	PanOption.TransparentFilter1 = ui.hslTransparentFilter1->value();
	PanOption.TransparentFilter2 = ui.hslTransparentFilter2->value();

	TrancpFilter = 150;
	ui.cbPanType->setCurrentIndex(0);
	ui.cbWfMode->setCurrentIndex(1);
	pColorGradTop->setColor(QColor(8, 255, 123));
	pColorGradBot->setColor(QColor(0, 62, 22));
	pColorGradBack->setColor(QColor(0, 0, 0, 255));
	// v328: the gradient until the settings are read (was 2, the pictures: a slow machine showed
	// the first picture, the map, before its own background)
	ui.comboBox_2->setCurrentIndex(1);
	ui.comboBox_3->setCurrentIndex(0);
	ui.slSpGradSaturation->setValue(255);
	ui.slSpGradBrightness->setValue(255);

	PanType = 0;
	WfMode = 1;
	ColorGradTop = QColor(8, 255, 123);
	ColorGradBot = QColor(0, 62, 22);
	ColorGradBack = QColor(40, 0, 0, 255);
	ColorWFgrad = QColor(0, 41, 135);
    BackgroundType = 2;
    ImgBackgroundType = 0;
    TrancpGradTop = 255;
    TrancpGradBot = 255;
    ColorLineLines = QColor(197, 240, 255);
    ColorLineSpectrum = QColor(0, 41, 135);
    ColorLineBack = QColor(40, 0, 0, 255);
    TrancpSpectrumLine = 255;
    TrancpSpectrum = 180;

	PanOption.LineColor = pColorLineLines->getColor();
	PanOption.SpectrumColor = pColorLineSpectrum->getColor();
	PanOption.LineBackColor = pColorLineBack->getColor();
	PanOption.GradTopColor = pColorGradTop->getColor();
	PanOption.GradBotColor = pColorGradBot->getColor();
	PanOption.GradBgrnColor = pColorGradBack->getColor();
	PanOption.WfGradColor = pColorWFgrad->getColor();
	PanOption.ColorFilter1 = pColorFilter1->getColor();
	PanOption.ColorFilter1 = pColorFilter1->getColor();
	PanOption.ColorFilter2 = pColorFilter2->getColor();
	PanOption.ColorBand1 = pColorBandFilter1->getColor();
	PanOption.ColorBand2 = pColorBandFilter2->getColor();
	PanOption.ColorPitch1 = pColorPitch1->getColor();
	PanOption.ColorPitch2 = pColorPitch2->getColor();
	PanOption.LineBackColor2 = pColorSolidLineBack->getColor();
	PanOption.GradBgrnColor2 = pColorSolidBack->getColor();
	PanOption.TrancpSpectrumLine = ui.slTrancpSpectrum->value();
	PanOption.TrancpSpectrum = ui.slTrancpTop->value();
	PanOption.TrancpGradTop = ui.slSpGradSaturation->value();
	PanOption.TrancpGradBot = ui.slSpGradBrightness->value();
	PanOption.WfMode = ui.cbWfMode->currentIndex();
	PanOption.TrncpLineGrid = ui.horizontalSlider->value();
	PanOption.BackgroundType = ui.comboBox_2->currentIndex();
	PanOption.ImgBackgroundType = ui.comboBox_3->currentIndex();
	PanOption.StatePowerChange = ui.cbPowerChange->currentIndex();
	PanOption.WfMaxOffset = ui.sbWfMaxOffset->value();
	PanOption.WfMinOffset = ui.sbWfMinOffset->value();
	PanOption.SpMaxOffset = ui.sbSpMaxOffset->value();
	PanOption.SpMinOffset = ui.sbSpMinOffset->value();
	PanOption.Hysteresis = ui.sbHysteresis->value();

    PanOption.CustomColorGradTop = ColorGradTop;
    PanOption.CustomColorGradBot = ColorGradBot;
    PanOption.CustomColorGradBack = ColorGradBack;
    PanOption.CustomColorLineLines = ColorLineLines;
    PanOption.CustomColorLineSpectrum = ColorLineSpectrum;
    PanOption.CustomColorLineBack = ColorLineBack;
    PanOption.CustomColorWFgrad = ColorWFgrad;
    PanOption.CustomPanType = PanType;
    PanOption.CustomTrancpSpectrumLine = TrancpSpectrumLine;
    PanOption.CustomTrancpSpectrum = TrancpSpectrum;
    PanOption.CustomWfMode = WfMode;
    PanOption.CustomBackgroundType = BackgroundType;
    PanOption.CustomImgBackgroundType = ImgBackgroundType;
    PanOption.CustomTrancpGradTop = TrancpGradTop;
    PanOption.CustomTrancpGradBot = TrancpGradBot;
	Zoom = 1.0;
	ZoomPos = 0.0;

	connect(ui.cbDefaultSettingColor, SIGNAL(currentIndexChanged(int)), this, SLOT(ChangeStyle(int)));
	connect(ui.cbPanType, SIGNAL(currentIndexChanged(int)), this, SLOT(StyleChange(int)));
	connect(ui.cbWfMode, SIGNAL(currentIndexChanged(int)), this, SLOT(StyleChange(int)));
	connect(ui.comboBox_2, SIGNAL(currentIndexChanged(int)), this, SLOT(StyleChange(int)));
	connect(ui.comboBox_2, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [](int i) {
		qInfo("panorama: background %d (0 solid, 1 gradient, 2 picture)", i);	// v328: the log
	});
	connect(ui.comboBox_3, SIGNAL(currentIndexChanged(int)), this, SLOT(StyleChange(int)));
	connect(ui.slTrancpSpectrum, SIGNAL(valueChanged(int)), this, SLOT(StyleChange(int)));
	connect(ui.slTrancpTop, SIGNAL(valueChanged(int)), this, SLOT(StyleChange(int)));
	connect(ui.slSpGradSaturation, SIGNAL(valueChanged(int)), this, SLOT(StyleChange(int)));
	connect(ui.slSpGradBrightness, SIGNAL(valueChanged(int)), this, SLOT(StyleChange(int)));
	connect(ui.hslTransparentFilter1, SIGNAL(valueChanged(int)), this, SLOT(StyleChange(int)));
	connect(ui.hslTransparentFilter2, SIGNAL(valueChanged(int)), this, SLOT(StyleChange(int)));
	connect(pColorGradTop, SIGNAL(ColorChanged(QColor)), this, SLOT(StyleChange(QColor)));
	connect(pColorGradBot, SIGNAL(ColorChanged(QColor)), this, SLOT(StyleChange(QColor)));
	connect(pColorGradBack, SIGNAL(ColorChanged(QColor)), this, SLOT(StyleChange(QColor)));
	connect(pColorWFgrad, SIGNAL(ColorChanged(QColor)), this, SLOT(StyleChange(QColor)));
	connect(pColorLineLines, SIGNAL(ColorChanged(QColor)), this, SLOT(StyleChange(QColor)));
	connect(pColorLineSpectrum, SIGNAL(ColorChanged(QColor)), this, SLOT(StyleChange(QColor)));
	connect(pColorLineBack, SIGNAL(ColorChanged(QColor)), this, SLOT(StyleChange(QColor)));
	connect(pColorFilter1, SIGNAL(ColorChanged(QColor)), this, SLOT(StyleChange(QColor)));
	connect(pColorFilter2, SIGNAL(ColorChanged(QColor)), this, SLOT(StyleChange(QColor)));
	connect(pColorBandFilter1, SIGNAL(ColorChanged(QColor)), this, SLOT(StyleChange(QColor)));
	connect(pColorBandFilter2, SIGNAL(ColorChanged(QColor)), this, SLOT(StyleChange(QColor)));
	connect(pColorPitch1, SIGNAL(ColorChanged(QColor)), this, SLOT(StyleChange(QColor)));
	connect(pColorPitch2, SIGNAL(ColorChanged(QColor)), this, SLOT(StyleChange(QColor)));
	connect(&TimerWait, SIGNAL(timeout()), this, SLOT(EnableChangedStyle()));
	connect(&TimerWaitStyle, SIGNAL(timeout()), this, SLOT(EnableChangedWaitStyle()));
}

void PanoramOpt::scanBackgrounds()
{
	bgFiles.clear();
	ui.comboBox_3->blockSignals(true);
	ui.comboBox_3->clear();

	QDir dir(QCoreApplication::applicationDirPath() + "/Resources");
	QStringList filters;
	filters << "*.jpg" << "*.jpeg" << "*.png" << "*.bmp";
	QStringList files = dir.entryList(filters, QDir::Files | QDir::Readable, QDir::Name | QDir::IgnoreCase);
	for(int i = 0; i < files.size() && i < BG_MAX_FILES; i++)
	{
		QString path = dir.absoluteFilePath(files[i]);
		QImageReader rd(path);
		QSize sz = rd.size();
		if(!rd.canRead() || !sz.isValid())
		{
			qWarning("Background picture skipped (bad format): %s", qPrintable(path));
			continue;
		}
		if(sz.width() < BG_MIN_W || sz.height() < BG_MIN_H)
		{
			qWarning("Background picture skipped (%dx%d, need at least %dx%d): %s",
					 sz.width(), sz.height(), (int)BG_MIN_W, (int)BG_MIN_H, qPrintable(path));
			continue;
		}
		// menu name: file name without extension and without a leading order number,
		// "_" shown as a space ("03_Sea_sunset.jpg" -> "Sea sunset")
		QString name = QFileInfo(files[i]).completeBaseName();
		QString nice = name;
		nice.remove(QRegularExpression("^\\d+[ _.-]*"));
		nice.replace('_', ' ');
		nice = nice.trimmed();
		if(nice.isEmpty())
			nice = name;
		bgFiles << path;
		ui.comboBox_3->addItem(nice);
	}
	ui.comboBox_3->setEnabled(!bgFiles.isEmpty());
	if(bgFiles.isEmpty())
		ui.comboBox_3->addItem(tr("No pictures"));
	ui.comboBox_3->view()->setMinimumWidth(ui.comboBox_3->view()->sizeHintForColumn(0) + 24);
	ui.comboBox_3->blockSignals(false);
}

PanoramOpt::~PanoramOpt()
{
	delete pColorGradTop;
	delete pColorGradBot;
	delete pColorGradBack;
	delete pColorLineLines;
	delete pColorLineSpectrum;
	delete pColorLineBack;
	delete pColorWFgrad;
}

void PanoramOpt::readSettings(QSettings *pSettings)
{
	pSettings->beginGroup("Panorama");
		ui.cbPanMode->setCurrentIndex(pSettings->value("PanMode", 0).toInt());
        ui.cbPanType->setCurrentIndex(pSettings->value("PanType", 1).toInt());
		ui.chbChangeDDS->setChecked(pSettings->value("ChangeDDS", true).toBool());
		cbWfSpeed->setCurrentIndex(qBound(0, pSettings->value("WaterfallSpeed", 1).toInt(), 2));
		cbRemoteQuality->setCurrentIndex(qBound(0, pSettings->value("RemoteQuality", 0).toInt(), 2));
		chbBandPlan->setChecked(pSettings->value("BandPlan", true).toBool());
		chbHamOnly->setChecked(pSettings->value("BandPlanHamOnly", false).toBool());
		chbHamOnly->setEnabled(chbBandPlan->isChecked());
		cbBandPlanStyle->setCurrentIndex(qBound(0, pSettings->value("BandPlanStyle4", 0).toInt(), 2));	// 0 Shade, 1 Soft, 2 Hard
		cbBandPlanStyle->setEnabled(chbBandPlan->isChecked());
        ui.chbWheelChangeFilter->setChecked(pSettings->value("WheelChangeFilter", false).toBool());
		ui.chbSwapLeftRight->setChecked(pSettings->value("MouseLeftHanded", false).toBool());
        pColorLineLines->setColor(pSettings->value("ColorLineLines", QColor(0,255,0,255)).value<QColor>());
        pColorLineSpectrum->setColor(pSettings->value("ColorLineSpectrum", QColor(0,200,40,255)).value<QColor>());
        pColorLineBack->setColor(pSettings->value("ColorLineBack", QColor(0,50,30,255)).value<QColor>());
		pColorGradTop->setColor(pSettings->value("ColorGradTop", QColor(8, 255, 123)).value<QColor>());
		pColorGradBot->setColor(pSettings->value("ColorGradBot", QColor(0, 62, 22)).value<QColor>());
        pColorGradBack->setColor(pSettings->value("ColorGradBack", QColor(8, 43, 33, 255)).value<QColor>());
		pColorWFgrad->setColor(pSettings->value("ColorWFgrad", QColor(0,213,255,255)).value<QColor>());
        pColorFilter1->setColor(pSettings->value("ColorFilter1",QColor(Qt::red)).value<QColor>());
		pColorFilter2->setColor(pSettings->value("ColorFilter2", QColor(31,182,220,180)).value<QColor>());
		pColorBandFilter1->setColor(pSettings->value("ColorBandFilter1", QColor(120,120,120,180)).value<QColor>());
		pColorBandFilter2->setColor(pSettings->value("ColorBandFilter2", QColor(100, 100, 120, 180)).value<QColor>());
        pColorPitch1->setColor(pSettings->value("ColorPitch1", QColor(Qt::green)).value<QColor>());
        pColorPitch2->setColor(pSettings->value("ColorPitch2", QColor(Qt::yellow)).value<QColor>());
		ui.hslTransparentFilter1->setValue(pSettings->value("TransparentFilter1", 128).toInt());
		ui.hslTransparentFilter2->setValue(pSettings->value("TransparentFilter2", 128).toInt());
		ui.slTrancpSpectrum->setValue(pSettings->value("TrancpSpectrum", 255).toInt());
        ui.slTrancpTop->setValue(pSettings->value("TrancpTop", 75).toInt());
		ui.slSpGradSaturation->setValue(pSettings->value("SpGradSaturation", 255).toInt());
		ui.slSpGradBrightness->setValue(pSettings->value("SpGradBrightness", 255).toInt());
		for(int i = 0; i < WF_COLOR_MAP_COUNT && i < 8; i++)	// Brightness, Contrast per palette
		{
			wfPalBright[i] = qBound(-50, pSettings->value(QString("WfBrightness_%1").arg(i), 15).toInt(), 50);
			wfPalContrast[i] = qBound(0, pSettings->value(QString("WfContrast_%1").arg(i), 30).toInt(), 100);
		}
		wfPalPrev = -1;
		// the colour sets of the palettes; a palette without one (the first start of this version):
		// the colours in use now become its set (Aether: its own colours)
		for(int i = 0; i < WF_COLOR_MAP_COUNT && i < 8; i++)
		{
			const QString name = WF_COLOR_MAPS[i].name;
			const QString k = "PalColors_" + name + "_";
			if(pSettings->contains(k + "Line"))
			{
				palCol[i].line = pSettings->value(k + "Line").value<QColor>();
				palCol[i].fill = pSettings->value(k + "Fill", palCol[i].line).value<QColor>();
				palCol[i].lineA = qBound(0, pSettings->value(k + "LineAlpha", 255).toInt(), 255);
				palCol[i].fillA = qBound(0, pSettings->value(k + "FillAlpha", 70).toInt(), 255);
				palCol[i].valid = true;
			}
			else if(!palCol[i].valid)
				palColorsSave(i);
		}
		{
			int pal = qBound(0, pSettings->value("WfPalette", 0).toInt(), ui.cbWfMode->count() - 1);
			ui.cbWfMode->setCurrentIndex(pal);
			ui.sbWfMinOffset->setValue(wfPalBright[pal]);
			ui.sbWfMaxOffset->setValue(wfPalContrast[pal]);
			wfPalPrev = pal;
		}
        ui.comboBox_2->setCurrentIndex(pSettings->value("BackgroundType", 1).toInt());
		{
			// the picture list depends on the Resources folder: look the saved picture up by name first
			int img = ui.comboBox_3->findText(pSettings->value("ImgBackgroundName", "").toString());
			if(img < 0)
				img = pSettings->value("ImgBackgroundType", 0).toInt();
			ui.comboBox_3->setCurrentIndex(qBound(0, img, qMax(0, ui.comboBox_3->count() - 1)));
		}
		ui.cbPowerChange->setCurrentIndex(pSettings->value("StatePowerChange", 1).toInt());
		ui.horizontalSlider->setValue(pSettings->value("TrncpLineGrid", 30).toInt());
		ui.cbAutoLevel->setCurrentIndex(qBound(0, pSettings->value("AutoLevelMode", 0).toInt(), 2));	// 0 Auto, 1 Semi, 2 Manual
		cbWheelSpeed->setCurrentIndex(qBound(0, pSettings->value("WheelSpeed", 2).toInt(), 4));
		cb3dStyle->setCurrentIndex(qBound(0, pSettings->value("Pan3DStyle", 1).toInt(), 1));
		cbWfFilter->setCurrentIndex(qBound(0, pSettings->value("WfFilter", 0).toInt(), 2));
		sb3dGain->setValue(qBound(0, pSettings->value("Pan3DGain", 70).toInt(), 100));
		sb3dFloor->setValue(qBound(-30, pSettings->value("Pan3DFloor", -6).toInt(), 30));
		sb3dSpan->setValue(qBound(0, pSettings->value("Pan3DSpan", 100).toInt(), 100));
		ui.sbSpMaxOffset->setValue(pSettings->value("SpMaxOffset", 0).toInt());
		ui.sbSpMinOffset->setValue(pSettings->value("SpMinOffset", 0).toInt());
		ui.sbHysteresis->setValue(pSettings->value("Hysteresis", 5).toInt());
		sbAutoAttTarget->setValue(qBound(-160, pSettings->value("AutoAttTarget", -120).toInt(), -40));
		sbAutoAttHyst->setValue(qBound(0, pSettings->value("AutoAttHysteresis", 3).toInt(), 5));
		ui.chbGridOn->setChecked(pSettings->value("GridOn", true).toBool());
		ui.chbPanInfo->setChecked(pSettings->value("ShowInfo", true).toBool());	// panorama readouts (Info)
		ColorGradTop = pSettings->value("ColorGradTop", QColor(8, 255, 123)).value<QColor>();
		ColorGradBot = pSettings->value("ColorGradBot", QColor(0, 62, 22)).value<QColor>();
        ColorGradBack = pSettings->value("ColorGradBack", QColor(8, 43, 33, 255)).value<QColor>();
        ColorLineLines = pSettings->value("ColorLineLines", QColor(0,255,0,255)).value<QColor>();
        ColorLineSpectrum = pSettings->value("ColorLineSpectrum", QColor(0,200,40,255)).value<QColor>();
        ColorLineBack = pSettings->value("ColorLineBack", QColor(0,50,30,255)).value<QColor>();
		ColorWFgrad = pSettings->value("ColorWFgrad", QColor(0, 41, 135)).value<QColor>();
        PanType = pSettings->value("CustomPanType", 1).toInt();
		TrancpSpectrumLine = pSettings->value("CustomTrancpSpectrumLine", 255).toInt();
        TrancpSpectrum = pSettings->value("CustomTrancpSpectrum", 75).toInt();
		WfMode = pSettings->value("CustomWfMode", 1).toInt();
		BackgroundType = pSettings->value("CustomBackgroundType", 2).toInt();
		ImgBackgroundType = pSettings->value("CustomImgBackgroundType", 0).toInt();
		TrancpGradTop = pSettings->value("CustomTrancpGradTop", 255).toInt();
		TrancpGradBot = pSettings->value("CustomTrancpGradBot", 255).toInt();
        pColorSolidBack->setColor(pSettings->value("GradBgrnColor2", QColor(88,0,0,255)).value<QColor>());
		pColorSolidLineBack->setColor(pSettings->value("LineBackColor2", QColor(20,20,20,255)).value<QColor>());
		ui.cbDefaultSettingColor->setCurrentIndex(pSettings->value("StyleType", 0).toInt());
		ui.chbGridMoving->setChecked(pSettings->value("GridMoving", false).toBool());
		ui.chbGridSlowDown->setChecked(pSettings->value("GridSlowDown", false).toBool());
		ui.slLevelSlowdown->setValue(pSettings->value("LevelSlowdown", 9800).toInt());
		Zoom = pSettings->value("Zoom", 1).toDouble();
		ZoomPos = pSettings->value("ZoomPos", 0).toDouble();
		ui.cbStepFilter->setCurrentIndex(pSettings->value("StepFilter", 0).toInt());
		PanOption.OffsetDbm = pSettings->value("OffsetDbm", 0).toFloat();
		PanOption.LenDbm = pSettings->value("LenDbm", 50).toFloat();
        PanOption.RulePosY = pSettings->value("RulePos", 0).toFloat();
        PanOption.TypeCursor = pSettings->value("CursorType", 1).toInt();
		PanOption.ZoomPos = ZoomPos;
		ui.chbStopWhenTx->setChecked(pSettings->value("StopWhenTx2", false).toBool());	// off by default (Micron gives the spectrum during TX)
	pSettings->endGroup();

	emit ChangeSettings();
	emit SignalChangeStyle(0);
}

void PanoramOpt::writeSettings(QSettings *pSettings)
{
	pSettings->beginGroup("Panorama");
		pSettings->setValue("PanMode", ui.cbPanMode->currentIndex());
		pSettings->setValue("PanType", ui.cbPanType->currentIndex());
		pSettings->setValue("ChangeDDS", ui.chbChangeDDS->isChecked());
		pSettings->setValue("WaterfallSpeed", cbWfSpeed->currentIndex());
		pSettings->setValue("RemoteQuality", cbRemoteQuality->currentIndex());
		pSettings->setValue("BandPlan", chbBandPlan->isChecked());
		pSettings->setValue("BandPlanHamOnly", chbHamOnly->isChecked());
		pSettings->setValue("BandPlanStyle4", cbBandPlanStyle->currentIndex());
        pSettings->setValue("WheelChangeFilter", ui.chbWheelChangeFilter->isChecked());
		pSettings->setValue("MouseLeftHanded", ui.chbSwapLeftRight->isChecked());
		pSettings->setValue("ColorLineLines", pColorLineLines->getColor());
		pSettings->setValue("ColorLineSpectrum", pColorLineSpectrum->getColor());
		pSettings->setValue("ColorLineBack", pColorLineBack->getColor());
		pSettings->setValue("ColorGradTop", pColorGradTop->getColor());
		pSettings->setValue("ColorGradBot", pColorGradBot->getColor());
		pSettings->setValue("ColorGradBack", pColorGradBack->getColor());
		pSettings->setValue("ColorWFgrad", pColorWFgrad->getColor());
		pSettings->setValue("ColorFilter1", pColorFilter1->getColor());
		pSettings->setValue("ColorFilter2", pColorFilter2->getColor());
		pSettings->setValue("ColorBandFilter1", pColorBandFilter1->getColor());
		pSettings->setValue("ColorBandFilter2", pColorBandFilter2->getColor());
		pSettings->setValue("ColorPitch1", pColorPitch1->getColor());
		pSettings->setValue("ColorPitch2", pColorPitch2->getColor());
		pSettings->setValue("TransparentFilter1", ui.hslTransparentFilter1->value());
		pSettings->setValue("TransparentFilter2", ui.hslTransparentFilter2->value());
		pSettings->setValue("TrancpSpectrum", ui.slTrancpSpectrum->value());
		pSettings->setValue("TrancpTop", ui.slTrancpTop->value());
		pSettings->setValue("SpGradSaturation", ui.slSpGradSaturation->value());
		pSettings->setValue("SpGradBrightness", ui.slSpGradBrightness->value());
		pSettings->setValue("WfPalette", ui.cbWfMode->currentIndex());
		pSettings->setValue("BackgroundType", ui.comboBox_2->currentIndex());
		pSettings->setValue("ImgBackgroundType", ui.comboBox_3->currentIndex());
		pSettings->setValue("ImgBackgroundName", ui.comboBox_3->currentText());
		pSettings->setValue("StatePowerChange", ui.cbPowerChange->currentIndex());
		pSettings->setValue("TrncpLineGrid", ui.horizontalSlider->value());
		pSettings->setValue("AutoLevelMode", ui.cbAutoLevel->currentIndex());
		pSettings->setValue("WheelSpeed", cbWheelSpeed->currentIndex());
		pSettings->setValue("Pan3DStyle", cb3dStyle->currentIndex());
		pSettings->setValue("WfFilter", cbWfFilter->currentIndex());
		pSettings->setValue("Pan3DGain", sb3dGain->value());
		pSettings->setValue("Pan3DFloor", sb3dFloor->value());
		pSettings->setValue("Pan3DSpan", sb3dSpan->value());
		if(wfPalPrev >= 0 && wfPalPrev < 8)					// the current palette's values
		{
			wfPalBright[wfPalPrev] = ui.sbWfMinOffset->value();
			wfPalContrast[wfPalPrev] = ui.sbWfMaxOffset->value();
			palColorsSave(wfPalPrev);
		}
		for(int i = 0; i < WF_COLOR_MAP_COUNT && i < 8; i++)
			if(palCol[i].valid)
			{
				const QString k = QString("PalColors_") + WF_COLOR_MAPS[i].name + "_";
				pSettings->setValue(k + "Line", palCol[i].line);
				pSettings->setValue(k + "Fill", palCol[i].fill);
				pSettings->setValue(k + "LineAlpha", palCol[i].lineA);
				pSettings->setValue(k + "FillAlpha", palCol[i].fillA);
			}
		for(int i = 0; i < WF_COLOR_MAP_COUNT && i < 8; i++)
		{
			pSettings->setValue(QString("WfBrightness_%1").arg(i), wfPalBright[i]);
			pSettings->setValue(QString("WfContrast_%1").arg(i), wfPalContrast[i]);
		}
		pSettings->setValue("SpMaxOffset", ui.sbSpMaxOffset->value());
		pSettings->setValue("SpMinOffset", ui.sbSpMinOffset->value());
		pSettings->setValue("Hysteresis", ui.sbHysteresis->value());
		pSettings->setValue("AutoAttTarget", sbAutoAttTarget->value());
		pSettings->setValue("AutoAttHysteresis", sbAutoAttHyst->value());
		pSettings->setValue("GridOn", ui.chbGridOn->isChecked());
		pSettings->setValue("ShowInfo", ui.chbPanInfo->isChecked());
		pSettings->setValue("ColorGradTop", ColorGradTop);
		pSettings->setValue("ColorGradBot", ColorGradBot);
		pSettings->setValue("ColorGradBack", ColorGradBack);
		pSettings->setValue("ColorLineLines", ColorLineLines);
		pSettings->setValue("ColorLineSpectrum", ColorLineSpectrum);
		pSettings->setValue("ColorLineBack", ColorLineBack);
		pSettings->setValue("ColorWFgrad", ColorWFgrad);
		pSettings->setValue("CustomPanType", PanType);
		pSettings->setValue("CustomTrancpSpectrumLine", TrancpSpectrumLine);
		pSettings->setValue("CustomTrancpSpectrum", TrancpSpectrum);
		pSettings->setValue("CustomWfMode", WfMode);
		pSettings->setValue("CustomBackgroundType", BackgroundType);
		pSettings->setValue("CustomImgBackgroundType", ImgBackgroundType);
		pSettings->setValue("CustomTrancpGradTop", TrancpGradTop);
		pSettings->setValue("CustomTrancpGradBot", TrancpGradBot);
		pSettings->setValue("GradBgrnColor2", pColorSolidBack->getColor());
		pSettings->setValue("LineBackColor2", pColorSolidLineBack->getColor());
		pSettings->setValue("StyleType", ui.cbDefaultSettingColor->currentIndex());
		pSettings->setValue("GridMoving", ui.chbGridMoving->isChecked());
		pSettings->setValue("GridSlowDown", ui.chbGridSlowDown->isChecked());
		pSettings->setValue("LevelSlowdown", ui.slLevelSlowdown->value());
		pSettings->setValue("Zoom", Zoom);
		pSettings->setValue("ZoomPos", ZoomPos);
		pSettings->setValue("StepFilter", ui.cbStepFilter->currentIndex());
		pSettings->setValue("OffsetDbm", PanOption.OffsetDbm);
		pSettings->setValue("LenDbm", PanOption.LenDbm);
		pSettings->setValue("RulePos", PanOption.RulePosY);
		pSettings->setValue("CursorType", PanOption.TypeCursor);
		pSettings->setValue("StopWhenTx2", ui.chbStopWhenTx->isChecked());
	pSettings->endGroup();
}

void PanoramOpt::palColorsSave(int pal)
{
	if(pal < 0 || pal >= 8 || pal >= WF_COLOR_MAP_COUNT)
		return;
	palCol[pal] = PalColors{ pColorLineLines->getColor(), pColorLineSpectrum->getColor(),
	                         ui.slTrancpSpectrum->value(), ui.slTrancpTop->value(), true };
}

void PanoramOpt::palColorsApply(int pal)
{
	if(pal < 0 || pal >= 8 || pal >= WF_COLOR_MAP_COUNT || !palCol[pal].valid)
		return;
	const PalColors c = palCol[pal];		// a copy: the signals below may save into palCol
	pColorLineLines->setColor(c.line);
	pColorLineSpectrum->setColor(c.fill);
	ui.slTrancpSpectrum->setValue(c.lineA);
	ui.slTrancpTop->setValue(c.fillA);
	emit SignalChangeStyle(0);			// the panorama takes the colours (ChangedAlphaColorSp)
}

double PanoramOpt::getZoom()
{
	return Zoom;
}

void PanoramOpt::ChangeStyle(int Type)
{
	if(!IsEnableWaitStyle)
		return;

	IsEnableChangedStyle = false;
	TimerWait.start(200);
	switch(Type)
	{
	case 0:
		ui.cbPanType->setCurrentIndex(1);
		pColorLineLines->setColor(QColor(131, 255, 103, 255));
		pColorLineSpectrum->setColor(QColor(32, 107, 73, 70));
		pColorLineBack->setColor(QColor(40, 0, 0, 255));
		ui.slTrancpSpectrum->setValue(255);
		ui.slTrancpTop->setValue(50);
		ui.cbWfMode->setCurrentIndex(1);
		ui.comboBox_2->setCurrentIndex(2);
		ui.comboBox_3->setCurrentIndex(1);
		pColorGradTop->setColor(QColor(0,255,162,255));
		pColorGradBot->setColor(QColor(32,107,73,255));
		pColorGradBack->setColor(QColor(88,0,0,255));
		pColorSolidBack->setColor(QColor(88,0,0,255));
		pColorLineLines->setColor(QColor(0,255,162,255));
		pColorLineSpectrum->setColor(QColor(32,107,73,255));
		pColorLineBack->setColor(QColor(88,0,0,255));
		pColorSolidLineBack->setColor(QColor(88,0,0,255));
	    pColorFilter1->setColor(Qt::red);
	    pColorFilter2->setColor(QColor(31,182,220,180));
	    pColorBandFilter1->setColor(QColor(120,120,120,180));
	    pColorBandFilter2->setColor(QColor(100, 100, 120, 180));
	    pColorPitch1->setColor(Qt::green);
	    pColorPitch2->setColor(Qt::yellow);
		ui.hslTransparentFilter1->setValue(100);
		ui.hslTransparentFilter2->setValue(100);
	    PanOption.GradTopColor = pColorGradTop->getColor();
	    PanOption.GradBotColor = pColorGradBot->getColor();
	    PanOption.GradBgrnColor = pColorGradBack->getColor();
	    PanOption.LineColor = pColorLineLines->getColor();
	    PanOption.SpectrumColor = pColorLineSpectrum->getColor();
	    PanOption.LineBackColor = pColorLineBack->getColor();
	    PanOption.WfGradColor = pColorWFgrad->getColor();
	    PanOption.PanType = ui.cbPanType->currentIndex();
	    PanOption.TrancpSpectrumLine = ui.slTrancpSpectrum->value();
	    PanOption.TrancpSpectrum = ui.slTrancpTop->value();
	    PanOption.WfMode = ui.cbWfMode->currentIndex();
	    PanOption.BackgroundType = ui.comboBox_2->currentIndex();
	    PanOption.ImgBackgroundType = ui.comboBox_3->currentIndex();
	    PanOption.TrancpGradTop = ui.slSpGradSaturation->value();
	    PanOption.TrancpGradBot = ui.slSpGradBrightness->value();
		break;
	case 1:
		ui.cbPanType->setCurrentIndex(0);
		ui.cbWfMode->setCurrentIndex(1);
		pColorGradTop->setColor(QColor(8, 255, 123));
		pColorGradBot->setColor(QColor(0, 62, 22));
		pColorGradBack->setColor(QColor(40, 0, 0, 255));
		ui.comboBox_2->setCurrentIndex(2);
		ui.comboBox_3->setCurrentIndex(0);
		ui.slSpGradSaturation->setValue(255);
		ui.slSpGradBrightness->setValue(255);
		pColorGradTop->setColor(QColor(0,255,162,255));
		pColorGradBot->setColor(QColor(32,107,73,255));
		pColorGradBack->setColor(QColor(88,0,0,255));
		pColorSolidBack->setColor(QColor(88,0,0,255));
		pColorLineLines->setColor(QColor(0,255,162,255));
		pColorLineSpectrum->setColor(QColor(32,107,73,255));
		pColorLineBack->setColor(QColor(88,0,0,255));
		pColorSolidLineBack->setColor(QColor(88,0,0,255));
	    pColorFilter1->setColor(Qt::red);
	    pColorFilter2->setColor(QColor(31,182,220,180));
	    pColorBandFilter1->setColor(QColor(120,120,120,180));
	    pColorBandFilter2->setColor(QColor(100, 100, 120, 180));
	    pColorPitch1->setColor(Qt::green);
	    pColorPitch2->setColor(Qt::yellow);
		ui.hslTransparentFilter1->setValue(100);
		ui.hslTransparentFilter2->setValue(100);
	    PanOption.GradTopColor = pColorGradTop->getColor();
	    PanOption.GradBotColor = pColorGradBot->getColor();
	    PanOption.GradBgrnColor = pColorGradBack->getColor();
	    PanOption.LineColor = pColorLineLines->getColor();
	    PanOption.SpectrumColor = pColorLineSpectrum->getColor();
	    PanOption.LineBackColor = pColorLineBack->getColor();
	    PanOption.WfGradColor = pColorWFgrad->getColor();
	    PanOption.PanType = ui.cbPanType->currentIndex();
	    PanOption.TrancpSpectrumLine = ui.slTrancpSpectrum->value();
	    PanOption.TrancpSpectrum = ui.slTrancpTop->value();
	    PanOption.WfMode = ui.cbWfMode->currentIndex();
	    PanOption.BackgroundType = ui.comboBox_2->currentIndex();
	    PanOption.ImgBackgroundType = ui.comboBox_3->currentIndex();
	    PanOption.TrancpGradTop = ui.slSpGradSaturation->value();
	    PanOption.TrancpGradBot = ui.slSpGradBrightness->value();
		break;
	case 2:
		ui.cbPanType->setCurrentIndex(0);
		ui.cbWfMode->setCurrentIndex(0);
		pColorGradTop->setColor(QColor(0, 255, 162));
		pColorGradBot->setColor(QColor(16, 54, 36));
		pColorGradBack->setColor(QColor(40, 0, 0, 255));
		ui.comboBox_2->setCurrentIndex(2);
		ui.comboBox_3->setCurrentIndex(2);
		ui.slSpGradSaturation->setValue(255);
		ui.slSpGradBrightness->setValue(255);
		pColorWFgrad->setColor(QColor(0, 88, 56));
		pColorGradTop->setColor(QColor(0,255,162,255));
		pColorGradBot->setColor(QColor(32,107,73,255));
		pColorGradBack->setColor(QColor(88,0,0,255));
		pColorSolidBack->setColor(QColor(88,0,0,255));
		pColorLineLines->setColor(QColor(0,255,162,255));
		pColorLineSpectrum->setColor(QColor(32,107,73,255));
		pColorLineBack->setColor(QColor(88,0,0,255));
		pColorSolidLineBack->setColor(QColor(88,0,0,255));
	    pColorFilter1->setColor(Qt::red);
	    pColorFilter2->setColor(QColor(31,182,220,180));
	    pColorBandFilter1->setColor(QColor(120,120,120,180));
	    pColorBandFilter2->setColor(QColor(100, 100, 120, 180));
	    pColorPitch1->setColor(Qt::green);
	    pColorPitch2->setColor(Qt::yellow);
		ui.hslTransparentFilter1->setValue(100);
		ui.hslTransparentFilter2->setValue(100);
	    PanOption.GradTopColor = pColorGradTop->getColor();
	    PanOption.GradBotColor = pColorGradBot->getColor();
	    PanOption.GradBgrnColor = pColorGradBack->getColor();
	    PanOption.LineColor = pColorLineLines->getColor();
	    PanOption.SpectrumColor = pColorLineSpectrum->getColor();
	    PanOption.LineBackColor = pColorLineBack->getColor();
	    PanOption.WfGradColor = pColorWFgrad->getColor();
	    PanOption.PanType = ui.cbPanType->currentIndex();
	    PanOption.TrancpSpectrumLine = ui.slTrancpSpectrum->value();
	    PanOption.TrancpSpectrum = ui.slTrancpTop->value();
	    PanOption.WfMode = ui.cbWfMode->currentIndex();
	    PanOption.BackgroundType = ui.comboBox_2->currentIndex();
	    PanOption.ImgBackgroundType = ui.comboBox_3->currentIndex();
	    PanOption.TrancpGradTop = ui.slSpGradSaturation->value();
	    PanOption.TrancpGradBot = ui.slSpGradBrightness->value();
		break;
	case 3:
		ui.cbPanType->setCurrentIndex(1);
		pColorLineLines->setColor(QColor(197, 240, 255));
		pColorLineSpectrum->setColor(QColor(0, 41, 135));
		pColorLineBack->setColor(QColor(40, 0, 0, 255));
		ui.slTrancpSpectrum->setValue(255);
		ui.slTrancpTop->setValue(180);
		ui.cbWfMode->setCurrentIndex(0);
		ui.comboBox_2->setCurrentIndex(2);
		ui.comboBox_3->setCurrentIndex(3);
		pColorWFgrad->setColor(QColor(0, 41, 135));
		pColorGradTop->setColor(QColor(0,255,162,255));
		pColorGradBot->setColor(QColor(32,107,73,255));
		pColorGradBack->setColor(QColor(88,0,0,255));
		pColorSolidBack->setColor(QColor(88,0,0,255));
		pColorLineLines->setColor(QColor(0,255,162,255));
		pColorLineSpectrum->setColor(QColor(32,107,73,255));
		pColorLineBack->setColor(QColor(88,0,0,255));
		pColorSolidLineBack->setColor(QColor(88,0,0,255));
	    pColorFilter1->setColor(Qt::red);
	    pColorFilter2->setColor(QColor(31,182,220,180));
	    pColorBandFilter1->setColor(QColor(120,120,120,180));
	    pColorBandFilter2->setColor(QColor(100, 100, 120, 180));
	    pColorPitch1->setColor(Qt::green);
	    pColorPitch2->setColor(Qt::yellow);
		ui.hslTransparentFilter1->setValue(100);
		ui.hslTransparentFilter2->setValue(100);
	    PanOption.GradTopColor = pColorGradTop->getColor();
	    PanOption.GradBotColor = pColorGradBot->getColor();
	    PanOption.GradBgrnColor = pColorGradBack->getColor();
	    PanOption.LineColor = pColorLineLines->getColor();
	    PanOption.SpectrumColor = pColorLineSpectrum->getColor();
	    PanOption.LineBackColor = pColorLineBack->getColor();
	    PanOption.WfGradColor = pColorWFgrad->getColor();
	    PanOption.PanType = ui.cbPanType->currentIndex();
	    PanOption.TrancpSpectrumLine = ui.slTrancpSpectrum->value();
	    PanOption.TrancpSpectrum = ui.slTrancpTop->value();
	    PanOption.WfMode = ui.cbWfMode->currentIndex();
	    PanOption.BackgroundType = ui.comboBox_2->currentIndex();
	    PanOption.ImgBackgroundType = ui.comboBox_3->currentIndex();
	    PanOption.TrancpGradTop = ui.slSpGradSaturation->value();
	    PanOption.TrancpGradBot = ui.slSpGradBrightness->value();
		break;
	case 4:
		PanOption.PanType = PanType;
		PanOption.LineColor = ColorLineLines;
		PanOption.SpectrumColor = ColorLineSpectrum;
		PanOption.LineBackColor = ColorLineBack;
		PanOption.TrancpSpectrumLine = TrancpSpectrumLine;
		PanOption.TrancpSpectrum = TrancpSpectrum;
		PanOption.WfMode = WfMode;
		PanOption.BackgroundType = BackgroundType;
		PanOption.ImgBackgroundType = ImgBackgroundType;
		PanOption.WfGradColor = ColorWFgrad;
		PanOption.GradTopColor = ColorGradTop;
		PanOption.GradBotColor = ColorGradBot;
		PanOption.GradBgrnColor = ColorGradBack;
		ui.cbPanType->setCurrentIndex(PanOption.PanType);
		pColorLineLines->setColor(PanOption.LineColor);
		pColorLineSpectrum->setColor(PanOption.SpectrumColor);
		pColorLineBack->setColor(PanOption.LineBackColor);
		pColorGradTop->setColor(PanOption.GradTopColor);
		pColorGradBot->setColor(PanOption.GradBotColor);
		pColorGradBack->setColor(PanOption.GradBgrnColor);
		pColorWFgrad->setColor(PanOption.WfGradColor);
		ui.slTrancpSpectrum->setValue(PanOption.TrancpSpectrumLine);
		ui.slTrancpTop->setValue(PanOption.TrancpSpectrum);
		ui.slSpGradSaturation->setValue(PanOption.TrancpGradTop);
		ui.slSpGradBrightness->setValue(PanOption.TrancpGradBot);
		ui.cbWfMode->setCurrentIndex(PanOption.WfMode);
		ui.comboBox_2->setCurrentIndex(PanOption.BackgroundType);
		ui.comboBox_3->setCurrentIndex(PanOption.ImgBackgroundType);
		pColorFilter1->setColor(PanOption.ColorFilter1);
		pColorFilter2->setColor(PanOption.ColorFilter2);
		pColorBandFilter1->setColor(PanOption.ColorBand1);
		pColorBandFilter2->setColor(PanOption.ColorBand2);
		pColorPitch1->setColor(PanOption.ColorPitch1);
		pColorPitch2->setColor(PanOption.ColorPitch2);
		ui.hslTransparentFilter1->setValue(PanOption.TransparentFilter1);
		ui.hslTransparentFilter2->setValue(PanOption.TransparentFilter2);
		break;
	default:
		break;
	}
	emit SignalChangeStyle(0);
}


void PanoramOpt::StyleChange(QColor i)
{
	StyleChange(0);
}

void PanoramOpt::StyleChange(int i)
{
	if(!IsEnableChangedStyle)
		return;

	PanOption.TransparentFilter1 = ui.hslTransparentFilter1->value();
	PanOption.TransparentFilter2 = ui.hslTransparentFilter2->value();
	IsEnableWaitStyle = false;
	TimerWaitStyle.start(200);
    ColorGradTop = pColorGradTop->getColor();
    ColorGradBot = pColorGradBot->getColor();
    ColorGradBack = pColorGradBack->getColor();
    ColorLineLines = pColorLineLines->getColor();
    ColorLineSpectrum = pColorLineSpectrum->getColor();
    ColorLineBack = pColorLineBack->getColor();
    ColorWFgrad = pColorWFgrad->getColor();
    PanType = ui.cbPanType->currentIndex();
    TrancpSpectrumLine = ui.slTrancpSpectrum->value();
    TrancpSpectrum = ui.slTrancpTop->value();
    WfMode = ui.cbWfMode->currentIndex();
    BackgroundType = ui.comboBox_2->currentIndex();
    ImgBackgroundType = ui.comboBox_3->currentIndex();
    TrancpGradTop = ui.slSpGradSaturation->value();
    TrancpGradBot = ui.slSpGradBrightness->value();
	PanOption.PanType = PanType;
	PanOption.LineColor = ColorLineLines;
	PanOption.SpectrumColor = ColorLineSpectrum;
	PanOption.LineBackColor = ColorLineBack;
	PanOption.TrancpSpectrumLine = TrancpSpectrumLine;
	PanOption.TrancpSpectrum = TrancpSpectrum;
	PanOption.WfMode = WfMode;
	PanOption.BackgroundType = BackgroundType;
	PanOption.ImgBackgroundType = ImgBackgroundType;
	PanOption.WfGradColor = ColorWFgrad;
	PanOption.GradTopColor = ColorGradTop;
	PanOption.GradBotColor = ColorGradBot;
	PanOption.GradBgrnColor = ColorGradBack;
	PanOption.ColorFilter1 = pColorFilter1->getColor();
	PanOption.ColorFilter2 = pColorFilter2->getColor();
	PanOption.ColorBand1 = pColorBandFilter1->getColor();
	PanOption.ColorBand2 = pColorBandFilter2->getColor();
	PanOption.ColorPitch1 = pColorPitch1->getColor();
	PanOption.ColorPitch2 = pColorPitch2->getColor();
    ui.cbDefaultSettingColor->setCurrentIndex(4);
    PanOption.StyleType = ui.cbDefaultSettingColor->currentIndex();
    emit SignalChangeStyle(0);
}

void PanoramOpt::EnableChangedStyle()
{
	IsEnableChangedStyle = true;
	TimerWait.stop();
}

void PanoramOpt::EnableChangedWaitStyle()
{
	IsEnableWaitStyle = true;
	TimerWaitStyle.stop();
}

void PanoramOpt::setZoom(double val)
{
	Zoom = val;
}

void PanoramOpt::setZoomPos(double val)
{
	ZoomPos = val;
}

double PanoramOpt::getZoomPos()
{
	return ZoomPos;
}

