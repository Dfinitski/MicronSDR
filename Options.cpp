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
#include <QtGlobal>

#include "Options.h"
#include "Theme.h"
#include "Frameless.h"
#include <QWheelEvent>
#include <QSlider>
#include "FwLoader.h"
#include <QtWidgets>

// a slider: one step per notch of the mouse wheel (Qt: the "scroll lines" setting, 3)
class WheelStep1 : public QObject
{
public:
	explicit WheelStep1(QSlider *s) : QObject(s), sl(s) {}
protected:
	bool eventFilter(QObject *, QEvent *e) override
	{
		if(e->type() != QEvent::Wheel)
			return false;
		QWheelEvent *w = static_cast<QWheelEvent *>(e);
		acc += w->angleDelta().y() != 0 ? w->angleDelta().y() : w->angleDelta().x();
		while(acc >= 120) { sl->setValue(sl->value() + 1); acc -= 120; }
		while(acc <= -120) { sl->setValue(sl->value() - 1); acc += 120; }
		return true;
	}
private:
	QSlider *sl;
	int acc = 0;
};


// The window has no system title bar (v312): a left press on an empty place of the page icon row
// (or of the window itself) moves the window
class OptionsMove : public QObject
{
public:
	OptionsMove(QWidget *win, QListWidget *list) : QObject(win), w(win), lw(list) {}
protected:
	bool eventFilter(QObject *o, QEvent *e) override
	{
		if(e->type() != QEvent::MouseButtonPress)
			return false;
		QMouseEvent *me = static_cast<QMouseEvent *>(e);
		if(me->button() != Qt::LeftButton || !w->windowHandle())
			return false;
		if(o == lw->viewport() && lw->itemAt(me->position().toPoint()))
			return false;						// an item: the page
		if(o == w && w->childAt(me->position().toPoint()))
			return false;
		w->windowHandle()->startSystemMove();
		return true;
	}
private:
	QWidget *w;
	QListWidget *lw;
};

// a grid layout in a group box: the margins and the spacing of the boxes of the .ui
static QGridLayout *boxGrid(QWidget *box)
{
	QGridLayout *g = new QGridLayout(box);
	g->setContentsMargins(10, 18, 10, 8);
	g->setHorizontalSpacing(8);
	g->setVerticalSpacing(5);
	return g;
}

// the end of a box grid: the free place under the rows (the box does not grow by it)
static void boxEnd(QGridLayout *g)
{
	const int r = g->rowCount();
	g->addItem(new QSpacerItem(0, 0, QSizePolicy::Minimum, QSizePolicy::Minimum), r, 0);
	g->setRowStretch(r, 1);
}

// v392: a white line glyph in another colour (its alpha kept)
static QPixmap tintedGlyph(const QString &file, const QColor &c)
{
	QPixmap pm(file);
	if(pm.isNull())
		return pm;
	QPainter p(&pm);
	p.setCompositionMode(QPainter::CompositionMode_SourceIn);
	p.fillRect(pm.rect(), c);
	p.end();
	return pm;
}

// the icons of the pages (images/Config/line, SVG sources in images/Config/src): thin line glyphs;
// v392: the pages not shown in the colour of the text under them (the list: color.text.primary
// of the theme; the glyphs are white in the files); the page shown: green as the checked buttons
// (#4E9D4E, the Selected mode of the icon), 32 px and 64 px (high DPI)
static QIcon pageIcon(const QString &name)
{
	const QString b = ":/images/Config/line/" + name;
	const QColor text = Theme::qcolor("color.text.primary");
	QIcon ic;
	ic.addPixmap(tintedGlyph(b + ".png", text), QIcon::Normal);
	ic.addPixmap(tintedGlyph(b + "_64.png", text), QIcon::Normal);
	ic.addFile(b + "_sel.png", QSize(32, 32), QIcon::Selected);
	ic.addFile(b + "_sel_64.png", QSize(64, 64), QIcon::Selected);
	ic.addFile(b + "_sel.png", QSize(32, 32), QIcon::Active);
	ic.addFile(b + "_sel_64.png", QSize(64, 64), QIcon::Active);
	return ic;
}

Options::Options(QWidget *parent) : QWidget(parent)
{
	ui.setupUi(this);
	// no system title bar (v312): moved by an empty place of the icon row, closed by OK or Esc;
	// the frame: QWidget#OptionsClass in styles/controls.qss
	// v325: only where the frameless windows are on (Options.ini [Look] Frameless; main.cpp)
	if(Frameless::enabled())
		setWindowFlags(windowFlags() | Qt::FramelessWindowHint);
	setProperty("micronCaption", false);			// Frameless (v316): the shadow, no caption strip
	setAttribute(Qt::WA_StyledBackground, true);	// the frame of the style sheet is painted
	if(layout())
		layout()->setContentsMargins(1, 1, 1, 1);	// the pages inside the frame
	{
		OptionsMove *mv = new OptionsMove(this, ui.LwOptions);
		ui.LwOptions->viewport()->installEventFilter(mv);
		installEventFilter(mv);
		QShortcut *esc = new QShortcut(QKeySequence(Qt::Key_Escape), this);
		connect(esc, &QShortcut::activated, this, &QWidget::close);
	}

	SetupPluginList();

	ui.sbVoiceRepeatTime->setVisible(false);

	ui.tbSDR->setCurrentIndex(0);
	ui.SwMain->setCurrentIndex(0);

	// Micron-TRX: the receiver IQ comes over USB, so this page is the PC audio:
	// demodulated sound to the speakers and the microphone for transmit.
	ui.tbSDR->setTabText(0, "Audio");
	ui.swSdrType2->setTitle("Audio (PC sound card):");
	ui.swSdrType->setVisible(false);        // SunSDR options (DDS oscillator, transverter)
	// Config: the configuration file of the device chosen (Micron_TRX.cfg / Micron_RX.cfg next to the
	// program; the main window loads it)
	ui.label_80->setText("Device:");
	ui.pbPluginConfig->setToolTip("The configuration of the device chosen: Micron_TRX.cfg / Micron_RX.cfg next to the program\n"
	                              "(all the settings; not there yet: made from the settings now)");
	ui.label_59->setVisible(false);         // Line in gain: was the RX IQ level from the sound card
	ui.sbLineInGain->setVisible(false);
	ui.chbSwapLineIn->setVisible(false);    // I/Q swap of the sound card input
	ui.label_12->setVisible(false);         // Channels: always stereo now
	ui.cbPaChannels->setVisible(false);
	// Sample rate: not a choice any more. The DSP runs at the RX0 rate (48 kHz); the speakers
	// are opened at 48 kHz, or at 44.1 kHz with resampling if the device cannot (pa19).
	ui.label_4->setVisible(false);
	ui.cbPaSampleRate->setCurrentIndex(0);
	ui.cbPaSampleRate->setVisible(false);

	// "Low latency" box on the right of the Audio tab (the place of the hidden SunSDR box)
	gbLowLatency = new QGroupBox("Low latency", ui.swSdrType2->parentWidget());
	chbWasapiExclusive = new QCheckBox("WASAPI exclusive mode", gbLowLatency);
	chbWasapiExclusive->setToolTip(
		"Driver Windows WASAPI only: the speakers are opened exclusively, past the Windows mixer.\n"
		"Less delay; other programs cannot play sound on this device meanwhile.\n"
		"If the device refuses, the normal (shared) mode is used.");
	QLabel *lbMargin = new QLabel("RX buffer margin, ms:", gbLowLatency);
	sbRxMarginMs = new QSpinBox(gbLowLatency);
	sbRxMarginMs->setRange(8, 100);
	sbRxMarginMs->setValue(32);
	sbRxMarginMs->setToolTip(
		"Reserve of receiver samples from Micron-TRX above two audio buffers.\n"
		"USB brings ~12 ms of samples at a time: less than ~15 ms gives clicks (underruns).\n"
		"Default 32 ms.");
	lbAudioLatency = new QLabel(gbLowLatency);
	lbAudioLatency->setAlignment(Qt::AlignLeft | Qt::AlignTop);
	lbAudioLatency->setWordWrap(true);
	lbAudioLatency->setText("Delay: press Start");
	{
		QGridLayout *g = boxGrid(gbLowLatency);
		g->addWidget(chbWasapiExclusive, 0, 0, 1, 2);
		g->addWidget(lbMargin, 1, 0);
		g->addWidget(sbRxMarginMs, 1, 1);
		g->addWidget(lbAudioLatency, 2, 0, 1, 3);
		g->setRowStretch(3, 1);
		g->setColumnStretch(2, 1);
	}
	gbLowLatency->show();
	connect(chbWasapiExclusive, SIGNAL(stateChanged(int)), this, SLOT(soundChanged(int)));

	// "Audio codec" box under the sound card box: the codec of Micron-TRX
	gbCodec = new QGroupBox("Audio codec (Micron-TRX)", ui.swSdrType2->parentWidget());
	chbCodecMic = new QCheckBox("Codec microphone", gbCodec);
	chbCodecMic->setToolTip(
		"The microphone of Micron-TRX (codec NAU8810, MIC+ input, no bias) for transmit.\n"
		"The microphone of the sound card is not used then.\n"
		"The codec is switched on and set up at Start (SCP, 100 ms, the registers).");
	chbCodecSpk = new QCheckBox("Codec speaker", gbCodec);
	chbCodecSpk->setToolTip(
		"The receiver audio also to the speaker of Micron-TRX (codec NAU8810, BTL output,\n"
		"1.5x boost mode, no effects). The sound card keeps playing.\n"
		"Click on VOL in the main window: the slider for the sound card or for the codec.\n"
		"The codec options are used at the Start (the codec is set up once per start).");
	chbCodecBoost = new QCheckBox("Mic Boost 10 dB", gbCodec);
	chbCodecBoost->setToolTip("The codec microphone +10 dB: the PGA +20 dB instead of +10 dB.\n"
	                          "The codec: DC offset removed (high pass 3.7 Hz), a soft limiter at -6 dBFS\n"
	                          "(ALC limiter mode: the gain only goes down on peaks, ~1 ms attack).");
	chbCodecLoop = new QCheckBox("Test", gbCodec);
	chbCodecLoop->setToolTip(
		"Test of the speaker part: the microphone goes to the speaker inside the codec (ADC -> DAC,\n"
		"register 5 ADDAP), the audio from the PC (CDA) is not used. Heard: the codec DAC and the\n"
		"speaker work - then the PC audio does not reach the codec (FPGA I2S DAC data).\n"
		"Keep the volume low (acoustic feedback). Not saved.");
	chbCodecDacR = new QCheckBox("R", gbCodec);
	chbCodecDacR->hide();                   // the device sends the speaker audio in both slots
	chbCodecLoop->hide();                   // the test is not needed any more
	chbCodecDacR->setToolTip(
		"Test: the codec DAC takes its data (CDA) from the right I2S slot instead of the left one\n"
		"(register 4 DACPHS) - for checking in which slot the device sends the speaker audio. Not saved.");
	lbCodecState = new QLabel("Codec: off", gbCodec);
	lbCodecState->setToolTip(
		"Self-test at Start: the codec ADC is switched on (+20 dB boost = bit 8) and off; the microphone\n"
		"data (CDC) must show noise when it is on and go to zero when it is off.\n"
		"\"No answer\": the data stay zero - the writes (CDR) do not reach the codec, or it has no clock /\n"
		"power, or its I2S data do not reach the PC. Details: micron_log.txt");
	// the codec speaker level against the sound card (the sound card has the Windows mixer too)
	sbCodecTrim = new QSpinBox(gbCodec);
	sbCodecTrim->setRange(-40, 0);
	sbCodecTrim->setValue(0);
	sbCodecTrim->setSuffix(" dB");
	sbCodecTrim->setToolTip(
		"Codec speaker level: the trim of everything sent to the codec speaker (receiver and\n"
		"monitor), so that it is as loud as the sound card at the same VOL / MON setting.\n"
		"The sound card also goes through the Windows mixer: e.g. mixer at 50 % = about -6 dB\n"
		"(Windows volume curves differ: set it by ear). 0 dB: full scale = full scale.");
	// Keyer speed: a slider as the side tone level (the spin box stays, hidden, as the value
	// the program uses)
	ui.sbKeyerSpeed->hide();
	slKeyerSpeed = new QSlider(Qt::Horizontal, ui.gbKeyer);
	static_cast<QGridLayout *>(ui.gbKeyer->layout())->addWidget(slKeyerSpeed, 1, 1);
	slKeyerSpeed->setRange(ui.sbKeyerSpeed->minimum(), ui.sbKeyerSpeed->maximum());
	slKeyerSpeed->setValue(ui.sbKeyerSpeed->value());
	slKeyerSpeed->setToolTip(ui.sbKeyerSpeed->toolTip());
	ui.lbKeyerSpeed->setText(QString("Keyer speed: %1 WPM").arg(ui.sbKeyerSpeed->value()));
	slKeyerSpeed->setSingleStep(1);
	slKeyerSpeed->setPageStep(1);
	slKeyerSpeed->installEventFilter(new WheelStep1(slKeyerSpeed));     // the wheel: 1 WPM a notch
	connect(slKeyerSpeed, &QSlider::valueChanged, ui.sbKeyerSpeed, &QSpinBox::setValue);
	connect(ui.sbKeyerSpeed, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int v) {
		slKeyerSpeed->blockSignals(true);
		slKeyerSpeed->setValue(v);
		slKeyerSpeed->blockSignals(false);
		ui.lbKeyerSpeed->setText(QString("Keyer speed: %1 WPM").arg(v));
	});
	// the device counters of the speaker stream (UCP 15 / 16 / 17)
	lbCodecDev = new QLabel("Device: -", gbCodec);
	lbCodecDev->setToolTip(
		"From the device (UCP, read only, each counter mod 256):\n"
		"CDA lost: CDA packets lost by SN (byte 15)\n"
		"buff error: speaker buffer overflows and underruns (byte 16)\n"
		"parse: bytes between packets that are not a preamble (byte 17)");
	{
		// microphone | boost, speaker | its level, the state, the counters of the device
		QGridLayout *g = boxGrid(gbCodec);
		QLabel *lbTrim = new QLabel("Speaker level:", gbCodec);
		lbTrim->setToolTip(sbCodecTrim->toolTip());
		g->addWidget(chbCodecMic, 0, 0);
		g->addWidget(chbCodecBoost, 0, 1, 1, 2);
		g->addWidget(chbCodecSpk, 1, 0);
		g->addWidget(lbTrim, 1, 1);
		g->addWidget(sbCodecTrim, 1, 2);
		g->addWidget(lbCodecState, 2, 0);
		g->addWidget(lbCodecDev, 2, 1, 1, 2);
		g->setColumnStretch(0, 1);
		boxEnd(g);
	}
	gbCodec->show();
	{
		// the Audio tab: the sound card and the codec on the left, the latency on the right
		QGridLayout *g = new QGridLayout(ui.swSdrType2->parentWidget());
		g->setContentsMargins(5, 5, 5, 5);
		g->setSpacing(6);
		g->addWidget(ui.swSdrType2, 0, 0);
		g->addWidget(gbCodec, 1, 0);
		g->addWidget(gbLowLatency, 0, 1, 2, 1);
		g->setRowStretch(1, 1);
		g->setColumnStretch(0, 3);
		g->setColumnStretch(1, 2);
	}

	// DSP tab: the receivers are QUISK + WDSP, the transmitter WDSP TXA. The boxes of the old
	// DttSP-only settings are hidden: the LMS NR values, the DttSP AGC values, the window of
	// the DttSP spectrum. The right column: Noise blanker, ALC; the AGC box gets the width.
	{
		QWidget *gone[] = { ui.label_20, ui.label_47, ui.label_19, ui.label_21,
		                    ui.sbNrTaps, ui.sbNrDelay, ui.sbNrGain, ui.sbNrLeak,
		                    ui.label_31, ui.label_33, ui.label_37, ui.label_35, ui.label_36, ui.label_32,
		                    ui.label_34, ui.sbAgcSlope, ui.sbAgcAttak, ui.sbAgcDecay, ui.sbAgcHang,
		                    ui.sbAgcFixGain, ui.sbAgcGain, ui.sbAgcHangThresh, ui.groupBox_15 };
		for(QWidget *w : gone)
			w->hide();
	}
	// NR box: the noise reduction is set at the NR button of the main window now (v385: its arrow
	// the method NNR / DFNNR / NR2, the right mouse button their settings); here only the hint
	lbNrHint = new QLabel("NNR, DFNNR, NR2: the method with the arrow of the NR button,\n"
	                      "their settings with the right mouse button on it.", ui.groupBox_12);
	lbNrHint->setWordWrap(true);
	{
		QGridLayout *g = boxGrid(ui.groupBox_12);
		g->addWidget(lbNrHint, 0, 0);
		g->setColumnStretch(0, 1);
		boxEnd(g);
	}
	ui.sbAnfGain->setToolTip("WDSP ANF: two_mu = value x 0.00001 (10 = WDSP default)");
	ui.sbAnfLeak->setToolTip("WDSP ANF: leakage = value x 0.1 (1 = WDSP default)");
	// AGC box: the QUISK AGC. The RF slider of the main window moves the input of the AGC
	// against its characteristic (0 .. -60 dB); here the maximum gain = the gain at RF 0 dB.
	lbQAgcMax = new QLabel("Max gain:", ui.groupBox_18);
	sbQAgcMax = new QSpinBox(ui.groupBox_18);
	sbQAgcMax->setRange(40, 140);
	sbQAgcMax->setValue(120);
	sbQAgcMax->setSuffix(" dB");
	sbQAgcMax->setToolTip(
		"The AGC gain with the RF slider at the right end (0 dB): the most sensitive setting.\n"
		"Weak signals and the noise get this gain, strong ones are held at the AGC level.\n"
		"The RF slider lowers it by up to 60 dB. AGC off: the fixed gain is the same (max gain + RF).");
	chbQAgcNormNoise = new QCheckBox("Normalized noise", ui.groupBox_18);
	chbQAgcNormNoise->setChecked(false);
	chbQAgcNormNoise->setToolTip(
		"Auto RF: the noise sounds the same in every filter (narrow CW as loud as wide AM).\n"
		"Off: the Noise target is for a 2.4 kHz filter - a narrower filter sounds quieter,\n"
		"a wider one louder, as on any receiver.");
	chbQAgcAutoRf = new QCheckBox("Auto RF", ui.groupBox_18);
	chbQAgcAutoRf->setToolTip(
		"The RF slider is moved by the program, slowly: the band noise always sounds at the\n"
		"Noise level below the loudest signals. The noise is taken from the panorama noise floor\n"
		"(as ATT Auto), its loudness in the receiver is learned by itself while you listen.\n"
		"Moving the slider by hand: it is used, then the automatic brings it back.");
	lbQAgcNoise = new QLabel("Noise:", ui.groupBox_18);
	sbQAgcNoise = new QSpinBox(ui.groupBox_18);
	sbQAgcNoise->setRange(-40, -6);
	sbQAgcNoise->setValue(-20);
	sbQAgcNoise->setSuffix(" dB");
	sbQAgcNoise->setToolTip(
		"Auto RF target: how loud the noise sounds against the loudest signals (the AGC level).\n"
		"-20 dB: the noise is well heard, a signal 20 dB above it is at full loudness.\n"
		"Quieter noise: a lower value (-25, -30). Louder: a higher one (-15).\n"
		"For a 2.4 kHz filter (Normalized noise off): a narrower filter sounds quieter, a wider one louder.\n"
		"Max gain stays the limit: on a quiet band the noise can be below this.");
	// AGC look-ahead (QUISK) and the receiver filter now, on the right of the AGC box
	QLabel *lbLook = new QLabel("AGC delay:", ui.groupBox_18);
	sbAgcLookMs = new QSpinBox(ui.groupBox_18);
	sbAgcLookMs->setRange(2, 50);
	sbAgcLookMs->setValue(15);
	sbAgcLookMs->setSuffix(" ms");
	sbAgcLookMs->setToolTip(
		"AGC look-ahead (QUISK): the gain goes down in this time before a strong signal\n"
		"reaches the speakers - no clicks, no overshoot. Adds this delay. QUISK: 15 ms.\n"
		"Kept for each mode group, as the other AGC settings.");
	lbRxDspInfo = new QLabel(ui.groupBox_18);
	lbRxDspInfo->setAlignment(Qt::AlignLeft | Qt::AlignTop);
	lbRxDspInfo->setWordWrap(true);
	lbQAgcNow = new QLabel(ui.groupBox_18);
	lbQAgcNow->setAlignment(Qt::AlignLeft | Qt::AlignTop);
	lbQAgcNow->setWordWrap(true);
	{
		// max gain, look-ahead; Auto RF and its target; then the state now
		QGridLayout *g = boxGrid(ui.groupBox_18);
		g->addWidget(lbQAgcMax, 0, 0);
		g->addWidget(sbQAgcMax, 0, 1);
		g->addWidget(lbLook, 1, 0);
		g->addWidget(sbAgcLookMs, 1, 1);
		g->addWidget(chbQAgcAutoRf, 2, 0, 1, 2);
		g->addWidget(lbQAgcNoise, 3, 0);
		g->addWidget(sbQAgcNoise, 3, 1);
		g->addWidget(chbQAgcNormNoise, 4, 0, 1, 2);
		g->addWidget(lbQAgcNow, 5, 0, 1, 3);
		g->addWidget(lbRxDspInfo, 6, 0, 1, 3);
		g->setColumnStretch(2, 1);
		boxEnd(g);
	}

	// Firmware page, after Keyer: the bootloader of SDR-Micron_Bootloader.pyw
	// Tx/Rx page, the free place under the monitor limiter: FreeDV - the texts it sends:
	//   the 8 characters (A-Z, 0-9): RADE - in the end-of-over frame; 1600 / 700D / 700E - the
	//   protected (reliable, LDPC) text, as FreeDV-GUI sends the callsign; received ones: on the
	//   S-meter. Free text on: 1600 / 700D / 700E send the free text of the panel under the
	//   panorama instead (RX / TX fields, 60 characters).
	{
		QGroupBox *g = new QGroupBox("FreeDV", ui.page_10);
		QLabel *l = new QLabel("Callsign / text, 8 characters (A-Z, 0-9):", g);
		leFdvCall = new QLineEdit(g);
		leFdvCall->setFixedWidth(100);
		leFdvCall->setAlignment(Qt::AlignCenter);
		leFdvCall->setMaxLength(8);
		// its look: the edit fields of styles/controls.qss (v312)
		leFdvCall->setValidator(new QRegularExpressionValidator(QRegularExpression("[A-Za-z0-9]{0,8}"), leFdvCall));
		leFdvCall->setToolTip("RADE: sent at the end of each transmission (the end-of-over frame).\n"
		                      "1600 / 700D / 700E: sent as the protected text (reliable text, LDPC, as\n"
		                      "FreeDV-GUI sends the callsign) - unless Free text is on.\n"
		                      "The 8 characters received (all modes): on the S-meter.");
		connect(leFdvCall, &QLineEdit::textEdited, this, [this](const QString &t) {
			if(t != t.toUpper())
			{
				int c = leFdvCall->cursorPosition();
				leFdvCall->setText(t.toUpper());
				leFdvCall->setCursorPosition(c);
			}
		});
		chbFdvFreeText = new QCheckBox("Free text (1600 / 700D / 700E)", g);
		chbFdvFreeText->setToolTip("On: 1600 / 700D / 700E send a free text (any ASCII, up to 60) instead of\n"
		                           "the 8 characters; the panel under the panorama: RX (received) and TX (sent).\n"
		                           "Off: no panel; the 8 characters are sent, the ones received are on the S-meter.\n"
		                           "RADE: always the 8 characters.");
		QLabel *h = new QLabel("Mode: the arrow of the FDV button.", g);
		h->setAlignment(Qt::AlignLeft | Qt::AlignTop);
		h->setWordWrap(true);
		QGridLayout *gl = boxGrid(g);
		gl->addWidget(l, 0, 0);
		gl->addWidget(leFdvCall, 1, 0, Qt::AlignLeft);
		gl->addWidget(chbFdvFreeText, 2, 0);
		gl->addWidget(h, 3, 0);
		boxEnd(gl);
		static_cast<QGridLayout *>(ui.page_10->layout())->addWidget(g, 2, 2, 1, 2);
	}

	fwLoader = new FwLoader(ui.SwMain);
	ui.SwMain->addWidget(fwLoader);
	{
		QListWidgetItem *last = ui.LwOptions->item(ui.LwOptions->count() - 1);
		QListWidgetItem *it = new QListWidgetItem(pageIcon("firmware"), "Firmware");
		if(last)
		{
			it->setFont(last->font());
			if(last->data(Qt::TextAlignmentRole).isValid())	// the items of the form have none: the view centres
				it->setTextAlignment(Qt::Alignment(last->textAlignment()));
			it->setSizeHint(last->sizeHint());
		}
		ui.LwOptions->addItem(it);
	}

	// Remote page (the last one): remote control. TCI box: the TCI server (TciServer, the
	// ExpertSDR3 TCI protocol over WebSocket, as in ExpertSDR3 / Thetis); its settings are
	// saved by the server (Options.ini, group TCI)
	{
		pageRemote = new QWidget(ui.SwMain);
		ui.SwMain->addWidget(pageRemote);
		QListWidgetItem *last = ui.LwOptions->item(ui.LwOptions->count() - 1);
		QListWidgetItem *it = new QListWidgetItem(pageIcon("remote"), "TCI");
		if(last)
		{
			it->setFont(last->font());
			if(last->data(Qt::TextAlignmentRole).isValid())	// the items of the form have none: the view centres
				it->setTextAlignment(Qt::Alignment(last->textAlignment()));
			it->setSizeHint(last->sizeHint());
		}
		ui.LwOptions->addItem(it);

		// 12 pages: the icon row does not wrap (a wrapped item would be hidden), it scrolls if
		// it does not fit
		ui.LwOptions->setWrapping(false);
		ui.LwOptions->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);

		gbTci = new QGroupBox("TCI", pageRemote);
		gbTci->setGeometry(5, 0, 590, 275);
		QWidget *g = gbTci;
		chbTciEnable = new QCheckBox("TCI server", g);
		chbTciEnable->setGeometry(10, 18, 110, 20);
		chbTciEnable->setToolTip("TCI (Transceiver Control Interface, ExpertSDR3): loggers, WSJT-X / JTDX,\n"
		                         "skimmers and other programs control the transceiver and get its audio over the network");
		lbTciStatus = new QLabel("Stopped", g);
		lbTciStatus->setGeometry(120, 18, 170, 20);
		QLabel *l = new QLabel("Address:", g);
		l->setGeometry(10, 44, 60, 22);
		cbTciAddr = new QComboBox(g);
		cbTciAddr->setGeometry(70, 44, 125, 22);
		cbTciAddr->setEditable(true);
		cbTciAddr->addItems(QStringList() << "127.0.0.1" << "0.0.0.0");
		cbTciAddr->setToolTip("127.0.0.1: programs on this computer only\n"
		                      "0.0.0.0: all network interfaces - other computers of the network can control the transceiver\n"
		                      "or the address of one interface of this computer");
		l = new QLabel("Port:", g);
		l->setGeometry(10, 70, 60, 22);
		sbTciPort = new QSpinBox(g);
		sbTciPort->setGeometry(70, 70, 70, 22);
		sbTciPort->setRange(1, 65535);
		sbTciPort->setValue(40001);
		pbTciPortDef = new QPushButton("Def", g);
		pbTciPortDef->setGeometry(145, 70, 50, 22);
		pbTciPortDef->setToolTip("127.0.0.1 : 40001 (the TCI default of ExpertSDR3)");
		connect(pbTciPortDef, &QPushButton::clicked, this, [this]() {
			cbTciAddr->setEditText("127.0.0.1");
			sbTciPort->setValue(40001);
		});
		l = new QLabel("Address or port: switch the server off and on to use", g);
		l->setGeometry(10, 94, 280, 16);
		QFont sf = l->font();
		sf.setPointSize(qMax(6, sf.pointSize() - 1));
		l->setFont(sf);
		chbTciEmuProto = new QCheckBox("Protocol: ExpertSDR3", g);
		chbTciEmuProto->setGeometry(10, 114, 280, 20);
		chbTciEmuProto->setChecked(true);
		chbTciEmuProto->setToolTip("The protocol name sent on connect: ExpertSDR3 (some programs work with it only)");
		chbTciEmuDev = new QCheckBox("Device: SunSDR2PRO (else Micron-TRX)", g);
		chbTciEmuDev->setGeometry(10, 134, 280, 20);
		chbTciEmuDev->setToolTip("The device name sent on connect: for programs that know the SunSDR only");
		chbTciInitState = new QCheckBox("Send the state on connect", g);
		chbTciInitState->setGeometry(10, 154, 280, 20);
		chbTciInitState->setChecked(true);
		chbTciCwOut = new QCheckBox("CWL / CWU sent as CW", g);
		chbTciCwOut->setGeometry(10, 174, 280, 20);
		chbTciCwOut->setChecked(true);
		chbTciCwAuto = new QCheckBox("CW received: CWL below 10 MHz, CWU above", g);
		chbTciCwAuto->setGeometry(10, 194, 280, 20);
		chbTciCwAuto->setChecked(true);
		chbTciCwAuto->setToolTip("Off: CW keeps the side of the CW mode in use (CWU when not in CW)");
		chbTciSwapIq = new QCheckBox("Swap IQ", g);
		chbTciSwapIq->setGeometry(10, 214, 90, 20);
		chbTciIq96 = new QCheckBox("IQ stream at 96 kHz", g);
		chbTciIq96->setGeometry(110, 214, 180, 20);
		chbTciIq96->setChecked(true);
		chbTciIq96->setToolTip("The receiver IQ (48 kHz) sent at 96 kHz: TCI Remote (ON7OFF) and other clients\n"
		                       "that need at least 96 kHz. The panorama of the client: the middle 48 kHz");
		l = new QLabel("Updates every:", g);
		l->setGeometry(10, 242, 90, 22);
		sbTciRate = new QSpinBox(g);
		sbTciRate->setGeometry(100, 242, 70, 22);
		sbTciRate->setRange(20, 1000);
		sbTciRate->setValue(50);
		sbTciRate->setSuffix(" ms");
		sbTciRate->setToolTip("The state changes (frequency, mode, ...) go to the clients at most this often");
		l = new QLabel("TX audio:", g);
		l->setGeometry(180, 242, 55, 22);
		cbTciTxCh = new QComboBox(g);
		cbTciTxCh->setGeometry(235, 242, 55, 22);
		cbTciTxCh->addItems(QStringList() << "L+R" << "L" << "R");
		cbTciTxCh->setToolTip("The channel of the TX audio a client sends (trx: ...,tci) that is transmitted");

		chbTciLog = new QCheckBox("Log", g);
		chbTciLog->setGeometry(300, 18, 60, 20);
		chbTciLog->setToolTip("The commands received (<) and sent (>), the audio streams not");
		pbTciLogClear = new QPushButton("Clear", g);
		pbTciLogClear->setGeometry(525, 16, 55, 22);
		pteTciLog = new QPlainTextEdit(g);
		pteTciLog->setGeometry(300, 42, 280, 224);
		pteTciLog->setReadOnly(true);
		pteTciLog->setMaximumBlockCount(1000);
		pteTciLog->setLineWrapMode(QPlainTextEdit::NoWrap);
		QFont mf("Consolas");
		mf.setStyleHint(QFont::Monospace);
		mf.setPointSize(8);
		pteTciLog->setFont(mf);
		connect(pbTciLogClear, &QPushButton::clicked, pteTciLog, &QPlainTextEdit::clear);
	}
	buildSpotsPage();
	// Ext Ctrl: its own content later; the old band / output matrix is not shown (the widgets stay:
	// the settings and the code use them)
	ui.chbExtCtrl->hide();
	ui.groupBox_2->hide();
	ui.groupBox_3->hide();
	{
		// the pages made in the .ui (their order there)
		static const char *const names[] = { "sdr", "dsp", "txrx", "display", "calibration", "cat",
		                                     "features", "panel", "extctrl", "keyer" };
		for(int i = 0; i < int(sizeof(names) / sizeof(names[0])) && i < ui.LwOptions->count(); i++)
			ui.LwOptions->item(i)->setIcon(pageIcon(names[i]));
		ui.LwOptions->setIconSize(QSize(32, 32));
		// the first page is shown: its icon lit from the start (the .ui has no current row)
		ui.LwOptions->setCurrentRow(0);
	}


    QString DocumentsLocation = QStandardPaths::writableLocation(QStandardPaths::HomeLocation);

	QDir dir;

	if(dir.exists(DocumentsLocation))
	{
		if(!dir.exists(DocumentsLocation + "/MicronSDR"))
			dir.mkdir(DocumentsLocation + "/MicronSDR");
		pathDefaultWaveIQ = DocumentsLocation + "/MicronSDR/";
	}
	else
	{
		if(dir.mkdir(QDir::homePath() + "/MicronSDR"))
			pathDefaultWaveIQ = QDir::homePath() + "/MicronSDR/";
		else
		{
			QMessageBox msgBox;
			msgBox.setText("Choose a directory where wave files will be located.");
			msgBox.exec();
			//
			QString path = QDir::homePath();
			if(path.isEmpty())
			{
				msgBox.setText("Wave file location:\n" + QDir::homePath());
				msgBox.exec();
				pathDefaultWaveIQ = QDir::homePath() + "/";
			}
			else
				pathDefaultWaveIQ = path + "/";
		}
	}
	pathDefaultWaveIQDefault = pathDefaultWaveIQ;
    ui.lbWavePathIQ->setText(pathDefaultWaveIQ);
	pProg0 = new QProcess(this);
	pProg1 = new QProcess(this);
	pProg2 = new QProcess(this);
	pProg3 = new QProcess(this);
	pProg4 = new QProcess(this);

   //prepare to pupulate list in combobox with serial ports
    ui.cbPttPortName->clear();
    ui.cbKeyPortName->clear();
    ui.cbKeyPortName->addItem("OFF");     // External Key: OFF (always first) or a COM port

       QList<QextPortInfo> ports = QextSerialEnumerator::getPorts();
       if (ports.size()!=0)
       {
           for (int i = 0; i < ports.size(); i++)
           {
                  ui.cbPttPortName->addItem(ports.at(i).portName.toLocal8Bit().constData(),0);
                  ui.cbKeyPortName->addItem(ports.at(i).portName.toLocal8Bit().constData(),0);
           }
       }


    #ifdef Q_OS_LINUX
        pPttPort = new QextSerialPort("/dev/ttyS0", QextSerialPort::EventDriven);
        pKeyPort = new QextSerialPort("/dev/ttyS0", QextSerialPort::EventDriven);
    #else
       pPttPort = new QextSerialPort("COM1", QextSerialPort::EventDriven);
       pKeyPort = new QextSerialPort("COM1", QextSerialPort::EventDriven);
    #endif /*Q_OS_LINUX*/

    connect(pPttPort, SIGNAL(dsrChanged(bool)), this, SLOT(OnPttDsr(bool)));
    connect(pPttPort, SIGNAL(ctsChanged(bool)), this, SLOT(OnPttCts(bool)));
    connect(pKeyPort, SIGNAL(dsrChanged(bool)), this, SLOT(OnKeyDsr(bool)));
    connect(pKeyPort, SIGNAL(ctsChanged(bool)), this, SLOT(OnKeyCts(bool)));
	connect(ui.LwOptions, SIGNAL(currentItemChanged(QListWidgetItem*, QListWidgetItem*)), this, SLOT(ChangePage(QListWidgetItem*, QListWidgetItem*)));
	connect(ui.pbOK, SIGNAL(clicked()), this, SLOT(OnOK()));
	connect(ui.pbProg0, SIGNAL(clicked()), this, SLOT(OnProg0()));
	connect(ui.pbProg1, SIGNAL(clicked()), this, SLOT(OnProg1()));
	connect(ui.pbProg2, SIGNAL(clicked()), this, SLOT(OnProg2()));
	connect(ui.pbProg3, SIGNAL(clicked()), this, SLOT(OnProg3()));
	connect(ui.pbProg4, SIGNAL(clicked()), this, SLOT(OnProg4()));
	connect(ui.pbOK, SIGNAL(clicked()), this, SLOT(LaunchProgs()));
	if(ui.chbExtCtrl->isChecked())
		OnEnableExControl(1);
	else
		OnEnableExControl(0);
	connect(ui.chbExtCtrl, SIGNAL(stateChanged(int)), this, SLOT(OnEnableExControl(int)));
	connect(ui.spinBox_0, SIGNAL(valueChanged(int)), this, SLOT(PowerCorrect160(int)));
	connect(ui.spinBox_1, SIGNAL(valueChanged(int)), this, SLOT(PowerCorrect80(int)));
	connect(ui.spinBox_2, SIGNAL(valueChanged(int)), this, SLOT(PowerCorrect60(int)));
	connect(ui.spinBox_3, SIGNAL(valueChanged(int)), this, SLOT(PowerCorrect40(int)));
	connect(ui.spinBox_4, SIGNAL(valueChanged(int)), this, SLOT(PowerCorrect30(int)));
	connect(ui.spinBox_5, SIGNAL(valueChanged(int)), this, SLOT(PowerCorrect20(int)));
	connect(ui.spinBox_6, SIGNAL(valueChanged(int)), this, SLOT(PowerCorrect17(int)));
	connect(ui.spinBox_7, SIGNAL(valueChanged(int)), this, SLOT(PowerCorrect15(int)));
	connect(ui.spinBox_8, SIGNAL(valueChanged(int)), this, SLOT(PowerCorrect12(int)));
	connect(ui.spinBox_9, SIGNAL(valueChanged(int)), this, SLOT(PowerCorrect10(int)));
	connect(ui.chbPttEnable, SIGNAL(clicked(bool)), this, SLOT(pttOpen(bool)));
	ui.chbPttDtr->setVisible(false);
	ui.chbPttRts->setVisible(false);
	connect(ui.cbKeyPortName, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int i) { keyOpen(i > 0); });
	connect(ui.cbPaDriver, SIGNAL(currentIndexChanged(int)), this, SLOT(soundDrvChanged(int)));
	connect(ui.cbPaIn, SIGNAL(currentIndexChanged(int)), this, SLOT(soundChanged(int)));
	connect(ui.cbPaOut, SIGNAL(currentIndexChanged(int)), this, SLOT(soundChanged(int)));
	connect(ui.cbPaBufferSize, SIGNAL(currentIndexChanged(int)), this, SLOT(soundChanged(int)));
	connect(ui.cbPaSampleRate, SIGNAL(currentIndexChanged(int)), this, SLOT(soundChanged(int)));
	connect(ui.cbPaChannels, SIGNAL(currentIndexChanged(int)), this, SLOT(soundChanged(int)));
	connect(ui.sbPaLattency, SIGNAL(valueChanged(int)), this, SLOT(soundChanged(int)));
	connect(ui.cbPaVacDriver, SIGNAL(currentIndexChanged(int)), this, SLOT(soundVacDrvChanged(int)));
	connect(ui.cbPaVacIn, SIGNAL(currentIndexChanged(int)), this, SLOT(soundVacChanged(int)));
	connect(ui.cbPaVacOut, SIGNAL(currentIndexChanged(int)), this, SLOT(soundVacChanged(int)));
	connect(ui.cbPaVacBufferSize, SIGNAL(currentIndexChanged(int)), this, SLOT(soundVacChanged(int)));
	connect(ui.cbPaVacSampleRate, SIGNAL(currentIndexChanged(int)), this, SLOT(soundVacChanged(int)));
	connect(ui.sbPaVacLattency, SIGNAL(valueChanged(int)), this, SLOT(soundVacChanged(int)));
	connect(ui.chbVacEnable, SIGNAL(stateChanged(int)), this, SLOT(soundChanged(int)));
	connect(ui.cbSdrType, SIGNAL(currentIndexChanged(int)), this, SLOT(OnSdrType(int)));
	connect(ui.cbSdrType, SIGNAL(currentIndexChanged(int)), this, SLOT(onSdrTypeChanged(int)));
	onEnableXvtrx(false);
	connect(ui.chbXvtrxEnable, SIGNAL(clicked(bool)), this, SLOT(onEnableXvtrx(bool)));
	connect(ui.pbWavePath, SIGNAL(clicked()), this, SLOT(openWaveDir()));
}

Options::~Options()
{
	delete pProg0;
	delete pProg1;
	delete pProg2;
	delete pProg3;
	delete pProg4;
    delete pPttPort;
    delete pKeyPort;
}

void Options::setWaveFilesDirLocation(QString path)
{
	if(path.isEmpty())
	{
		pathDefaultWaveIQ = getWaveFilesDirLocationDefault();
		ui.lbWavePathIQ->setText(pathDefaultWaveIQ);
		return;
	}
	QDir dir;
	if(!dir.exists(path))
	{
		QMessageBox msgBox;
		msgBox.setText("Directory does not exist!\n" + path);
		msgBox.setInformativeText("You want to create this directory?");
		msgBox.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
		msgBox.setDefaultButton(QMessageBox::Yes);
		int ret = msgBox.exec();
		if(ret == QMessageBox::Yes)
		{
			if(!dir.mkpath(path))
			{
				QMessageBox msgBox1;
				msgBox1.setText("I can't create directory!");
				msgBox1.setInformativeText("Default wave file directory:\n" + pathDefaultWaveIQ);
				msgBox1.exec();
				return;
			}
		}
	}
	else
	{
		if(path.right(1) != "/")
			pathDefaultWaveIQ = path + "/";
		else
			pathDefaultWaveIQ = path;
	}
	ui.lbWavePathIQ->setText(pathDefaultWaveIQ);
	emit wavePathChanged(pathDefaultWaveIQ);
}

QString Options::getWaveFilesDirLocation()
{
	return (pathDefaultWaveIQ);
}

QString Options::getWaveFilesDirLocationDefault()
{
	return (pathDefaultWaveIQDefault);
}

void Options::SetupPluginList()
{
	// Device plugins are not used any more: the hardware is the Micron-TRX (USB).
	// the devices: the transceiver Micron-TRX and the receiver SDR-Micron (no TX: the transmitter
	// controls off; the panorama from its 48 kHz IQ); Config: the configuration of the device
	ui.cbSdrType->clear();
	ui.cbSdrType->addItem("Micron TRX", QString());
	ui.cbSdrType->addItem("Micron RX", QString());
	ui.cbSdrType->setItemData(0, "Micron-TRX: the transceiver (USB)", Qt::ToolTipRole);
	ui.cbSdrType->setItemData(1, "SDR-Micron: the receiver (USB), no transmitter", Qt::ToolTipRole);
}

void Options::StartProgs()
{
	if(PathProg0.size() > 0)
	{
		FileInfo.setFile(PathProg0);
		if(!FileInfo.isFile())
		{
			PathProg0.clear();
			ui.leProg0->clear();
		}
		else
			DirProg0 = FileInfo.absoluteDir().absolutePath();
	}
	if(PathProg1.size() > 0)
	{
		FileInfo.setFile(PathProg1);
		if(!FileInfo.isFile())
		{
			PathProg1.clear();
			ui.leProg1->clear();
		}
		else
			DirProg1 = FileInfo.absoluteDir().absolutePath();
	}
	if(PathProg2.size() > 0)
	{
		FileInfo.setFile(PathProg2);
		if(!FileInfo.isFile())
		{
			PathProg2.clear();
			ui.leProg2->clear();
		}
		else
			DirProg2 = FileInfo.absoluteDir().absolutePath();
	}
	if(PathProg3.size() > 0)
	{
		FileInfo.setFile(PathProg3);
		if(!FileInfo.isFile())
		{
			PathProg3.clear();
			ui.leProg3->clear();
		}
		else
			DirProg3 = FileInfo.absoluteDir().absolutePath();
	}
	if(PathProg4.size() > 0)
	{
		FileInfo.setFile(PathProg4);
		if(!FileInfo.isFile())
		{
			PathProg4.clear();
			ui.leProg4->clear();
		}
		else
			DirProg4 = FileInfo.absoluteDir().absolutePath();
	}

	if(ui.cbProg0->isChecked())
	{
		pProg0->setWorkingDirectory(DirProg0);
		qDebug() << DirProg0;
		pProg0->start(PathProg0);

	}
	if(ui.cbProg1->isChecked())
	{
		pProg1->start(PathProg1, arguments);
	}
	if(ui.cbProg2->isChecked())
	{
		pProg2->start(PathProg2, arguments);
	}
	if(ui.cbProg3->isChecked())
	{
		pProg3->start(PathProg3, arguments);
	}
	if(ui.cbProg4->isChecked())
	{
		pProg4->start(PathProg4, arguments);
	}
}

void Options::StopProgs()
{
	if(ui.cbProg0->isChecked())
	{
		pProg0->terminate();
		if(!pProg0->waitForFinished(1000))
			pProg0->close();
	}
	if(ui.cbProg1->isChecked())
	{
		pProg1->terminate();
		if(!pProg1->waitForFinished(1000))
			pProg1->close();
	}
	if(ui.cbProg2->isChecked())
	{
		pProg2->terminate();
		if(!pProg2->waitForFinished(1000))
			pProg2->close();
	}
	if(ui.cbProg3->isChecked())
	{
		pProg3->terminate();
		if(!pProg3->waitForFinished(1000))
			pProg3->close();
	}
	if(ui.cbProg4->isChecked())
	{
		pProg4->terminate();
		if(!pProg4->waitForFinished(1000))
			pProg4->close();
	}
}

void Options::ChangePage(QListWidgetItem *current, QListWidgetItem *previous)
{
	QModelIndex p = ui.LwOptions->currentIndex();
	int i = p.row();
	ui.SwMain->setCurrentIndex(i);
}

void Options::OnOK()
{
	close();
}

void Options::OnCancel()
{
	close();
}

void Options::OnTxGainChange(int Val)
{
	emit TxMagRej(Val);
}

void Options::OnTxPhaseChange(int Val)
{
	emit TxPhaseRej(Val);
}

void Options::OnTxGainChangeCw(int Val)
{
	emit TxMagRejCw(Val);
}

void Options::OnTxPhaseChangeCw(int Val)
{
	emit TxPhaseRejCw(Val);
}

void Options::OnTxGainChangeAmFm(int Val)
{
	emit TxMagRejAmFm(Val);
}

void Options::OnTxPhaseChangeAmFm(int Val)
{
	emit TxPhaseRejAmFm(Val);
}

void Options::OnProg0()
{
	QString fileName = QFileDialog::getOpenFileName(this, tr("Open File"), "/home", tr("Programs (*.exe)"));
	if(fileName.isEmpty())
		return;
	PathProg0 = fileName;
	ui.leProg0->setText(PathProg0);
}

void Options::OnProg1()
{
	QString fileName = QFileDialog::getOpenFileName(this, tr("Open File"), "/home", tr("Programs (*.exe)"));
	if(fileName.isEmpty())
		return;
	PathProg1 = fileName;
	ui.leProg1->setText(PathProg1);
}

void Options::OnProg2()
{
	QString fileName = QFileDialog::getOpenFileName(this, tr("Open File"), "/home", tr("Programs (*.exe)"));
	if(fileName.isEmpty())
		return;
	PathProg2 = fileName;
	ui.leProg2->setText(PathProg2);
}

void Options::OnProg3()
{
	QString fileName = QFileDialog::getOpenFileName(this, tr("Open File"), "/home", tr("Programs (*.exe)"));
	if(fileName.isEmpty())
		return;
	PathProg3 = fileName;
	ui.leProg3->setText(PathProg3);
}

void Options::OnProg4()
{
	QString fileName = QFileDialog::getOpenFileName(this, tr("Open File"), "/home", tr("Programs (*.exe)"));
	if(fileName.isEmpty())
		return;
	PathProg4 = fileName;
	ui.leProg4->setText(PathProg4);
}

void Options::SetProg0(bool IsStarted, QString Path)
{
	ui.cbProg0->setChecked(IsStarted);

	if(Path.size() > 0)
	{
		PathProg0 = Path;
		ui.leProg0->setText(PathProg0);
		FileInfo.setFile(PathProg0);
		if(FileInfo.isFile())
		{
			DirProg0 = FileInfo.absoluteDir().absolutePath();
			if(ui.cbProg0->isChecked())
			{
				qDebug()<< "Working directory 0: " << DirProg0;
				pProg0->setWorkingDirectory(DirProg0);
				pProg0->start(PathProg0, arguments);
				pProg0->waitForStarted(1000);
			}
		}
		else
		{
			PathProg0.clear();
			ui.leProg0->clear();
			ui.cbProg0->setChecked(false);
		}
	}
}

void Options::SetProg1(bool IsStarted, QString Path)
{
	ui.cbProg1->setChecked(IsStarted);

	if(Path.size() > 0)
	{
		PathProg1 = Path;
		ui.leProg1->setText(PathProg1);
		FileInfo.setFile(PathProg1);
		if(FileInfo.isFile())
		{
			DirProg1 = FileInfo.absoluteDir().absolutePath();
			if(ui.cbProg1->isChecked())
			{
				qDebug()<< "Working directory 1: " << DirProg1;
				pProg1->setWorkingDirectory(DirProg1);
				pProg1->start(PathProg1, arguments);
				pProg1->waitForStarted(1000);
			}
		}
		else
		{
			PathProg1.clear();
			ui.leProg1->clear();
			ui.cbProg1->setChecked(false);
		}
	}
}

void Options::SetProg2(bool IsStarted, QString Path)
{
	ui.cbProg2->setChecked(IsStarted);

	if(Path.size() > 0)
	{
		PathProg2 = Path;
		ui.leProg2->setText(PathProg2);
		FileInfo.setFile(PathProg2);
		if(FileInfo.isFile())
		{
			DirProg2 = FileInfo.absoluteDir().absolutePath();
			if(ui.cbProg2->isChecked())
			{
				qDebug()<< "Working directory 2: " << DirProg2;
				pProg2->setWorkingDirectory(DirProg2);
				pProg2->start(PathProg2, arguments);
				pProg2->waitForStarted(1000);
			}
		}
		else
		{
			PathProg2.clear();
			ui.leProg2->clear();
			ui.cbProg2->setChecked(false);
		}
	}
}

void Options::SetProg3(bool IsStarted, QString Path)
{
	ui.cbProg3->setChecked(IsStarted);

	if(Path.size() > 0)
	{
		PathProg3 = Path;
		ui.leProg3->setText(PathProg3);
		FileInfo.setFile(PathProg3);
		if(FileInfo.isFile())
		{
			DirProg3 = FileInfo.absoluteDir().absolutePath();
			if(ui.cbProg3->isChecked())
			{
				qDebug()<< "Working directory 3: " << DirProg3;
				pProg3->setWorkingDirectory(DirProg3);
				pProg3->start(PathProg3, arguments);
				pProg3->waitForStarted(1000);
			}
		}
		else
		{
			PathProg3.clear();
			ui.leProg3->clear();
			ui.cbProg3->setChecked(false);
		}
	}
}

void Options::SetProg4(bool IsStarted, QString Path)
{
	ui.cbProg4->setChecked(IsStarted);

	if(Path.size() > 0)
	{
		PathProg4 = Path;
		ui.leProg4->setText(PathProg4);
		FileInfo.setFile(PathProg4);
		if(FileInfo.isFile())
		{
			DirProg4 = FileInfo.absoluteDir().absolutePath();
			if(ui.cbProg4->isChecked())
			{
				qDebug()<< "Working directory 4: " << DirProg4;
				pProg4->setWorkingDirectory(DirProg4);
				pProg4->start(PathProg4, arguments);
				pProg4->waitForStarted(1000);
			}
		}
		else
		{
			PathProg4.clear();
			ui.leProg4->clear();
			ui.cbProg4->setChecked(false);
		}
	}
}

void Options::LaunchProgs()
{
    if(ui.cbProg0->isChecked())
	{
		if(PathProg0.size() > 0)
		{
			FileInfo.setFile(PathProg0);
			DirProg0 = FileInfo.absoluteDir().absolutePath();
			pProg0->setWorkingDirectory(DirProg0);
			qDebug()<< "Working directory 0: " << DirProg0;
			pProg0->start(PathProg0, arguments);
			pProg0->waitForStarted(1000);
		}
	}
	if(ui.cbProg1->isChecked())
	{
		if(PathProg1.size() > 0)
		{
			FileInfo.setFile(PathProg1);
			DirProg1 = FileInfo.absoluteDir().absolutePath();
			pProg1->setWorkingDirectory(DirProg1);
			qDebug()<< "Working directory 1: " << DirProg1;
			pProg1->start(PathProg1, arguments);
			pProg1->waitForStarted(1000);
		}
	}
	if(ui.cbProg2->isChecked())
	{
		if(PathProg2.size() > 0)
		{
			FileInfo.setFile(PathProg2);
			DirProg2 = FileInfo.absoluteDir().absolutePath();
			pProg2->setWorkingDirectory(DirProg2);
			qDebug()<< "Working directory 2: " << DirProg2;
			pProg2->start(PathProg2, arguments);
			pProg2->waitForStarted(1000);
		}
	}
	if(ui.cbProg3->isChecked())
	{
		if(PathProg3.size() > 0)
		{
			FileInfo.setFile(PathProg3);
			DirProg3 = FileInfo.absoluteDir().absolutePath();
			pProg3->setWorkingDirectory(DirProg3);
			qDebug()<< "Working directory 3: " << DirProg3;
			pProg3->start(PathProg3, arguments);
			pProg3->waitForStarted(1000);
		}
	}
	if(ui.cbProg4->isChecked())
	{
		if(PathProg4.size() > 0)
		{
			FileInfo.setFile(PathProg4);
			DirProg4 = FileInfo.absoluteDir().absolutePath();
			pProg4->setWorkingDirectory(DirProg4);
			qDebug()<< "Working directory 4: " << DirProg4;
			pProg4->start(PathProg4, arguments);
			pProg4->waitForStarted(1000);
		}
	}
}

void Options::OnEnableExControl(int State)
{
	ui.groupBox_2->setEnabled((bool)State);
	ui.groupBox_3->setEnabled((bool)State);
}

void Options::GetPowerCorrection(BAND_MODE Band, float *pValDb)
{
	switch (Band) {
	case BAND160M:
        (*pValDb) = ui.spinBox_0->value();
		break;
	case BAND80M:
		(*pValDb) = ui.spinBox_1->value();
		break;
	case BAND60M:
		(*pValDb) = ui.spinBox_2->value();
		break;
	case BAND40M:
		(*pValDb) = ui.spinBox_3->value();
		break;
	case BAND30M:
		(*pValDb) = ui.spinBox_4->value();
		break;
	case BAND20M:
		(*pValDb) = ui.spinBox_5->value();
		break;
	case BAND17M:
		(*pValDb) = ui.spinBox_6->value();
		break;
	case BAND15M:
		(*pValDb) = ui.spinBox_7->value();
		break;
	case BAND12M:
		(*pValDb) = ui.spinBox_8->value();
		break;
	case BAND10M:
		(*pValDb) = ui.spinBox_9->value();
		break;
	case BAND6M:
		(*pValDb) = 100;		// 6 m: not used (the device works up to 35 MHz)
		break;
	case BAND2M:
		(*pValDb) = 100;		// 2 m: no power correction field (Micron-TRX HF)
		break;
	case BAND07M:
		(*pValDb) = 100;		// 70 cm: no power correction field
		break;
	default:
		break;
	}
}
void Options::SetPowerCorrection(BAND_MODE Band, float ValDb)
{
	switch (Band) {
	case BAND160M:
		ui.spinBox_0->setValue(ValDb);
		break;
	case BAND80M:
		ui.spinBox_1->setValue(ValDb);
		break;
	case BAND60M:
		ui.spinBox_2->setValue(ValDb);
		break;
	case BAND40M:
		ui.spinBox_3->setValue(ValDb);
		break;
	case BAND30M:
		ui.spinBox_4->setValue(ValDb);
		break;
	case BAND20M:
		ui.spinBox_5->setValue(ValDb);
		break;
	case BAND17M:
		ui.spinBox_6->setValue(ValDb);
		break;
	case BAND15M:
		ui.spinBox_7->setValue(ValDb);
		break;
	case BAND12M:
		ui.spinBox_8->setValue(ValDb);
		break;
	case BAND10M:
		ui.spinBox_9->setValue(ValDb);
		break;
	case BAND6M:
		Q_UNUSED(ValDb);
		break;
	case BAND2M:
		Q_UNUSED(ValDb);
		break;
	case BAND07M:
		Q_UNUSED(ValDb);
		break;
	default:
		break;
	}
}

void Options::SetWindowType(int type)
{
	if(type < 0)
		ui.cbWinType->setCurrentIndex(0);
	else if(type > 11)
		ui.cbWinType->setCurrentIndex(11);
	else
		ui.cbWinType->setCurrentIndex(type);
}

int Options::GetWindowType()
{
	return ui.cbWinType->currentIndex();
}

void Options::setSampleRate(uint value)
{
	if(value == 48000)
		ui.cbPaSampleRate->setCurrentIndex(0);
	else if(value == 96000)
		ui.cbPaSampleRate->setCurrentIndex(1);
	else if(value == 192000)
		ui.cbPaSampleRate->setCurrentIndex(2);
}

float Options::getSampleRate()
{
	return (float)(48000<<ui.cbPaSampleRate->currentIndex());
}

void Options::OnGlitchCompChanged(int Val)
{
	emit GlitchCompChanged(GlitchBuf);
}
void Options::PowerCorrect160(int Val)
{
	emit PowerCorrectChanged160(Val);
}
void Options::PowerCorrect80(int Val)
{
	emit PowerCorrectChanged80(Val);
}
void Options::PowerCorrect60(int Val)
{
	emit PowerCorrectChanged60(Val);
}
void Options::PowerCorrect40(int Val)
{
	emit PowerCorrectChanged40(Val);
}
void Options::PowerCorrect30(int Val)
{
	emit PowerCorrectChanged30(Val);
}
void Options::PowerCorrect20(int Val)
{
	emit PowerCorrectChanged20(Val);
}
void Options::PowerCorrect17(int Val)
{
	emit PowerCorrectChanged17(Val);
}
void Options::PowerCorrect15(int Val)
{
	emit PowerCorrectChanged15(Val);
}
void Options::PowerCorrect12(int Val)
{
	emit PowerCorrectChanged12(Val);
}
void Options::PowerCorrect10(int Val)
{
	emit PowerCorrectChanged10(Val);
}
void Options::PowerCorrect6(int Val)
{
	emit PowerCorrectChanged6(Val);
}
void Options::PowerCorrect2(int Val)
{
	emit PowerCorrectChanged2(Val);
}
void Options::PowerCorrect07(int Val)
{
	emit PowerCorrectChanged07(Val);
}
void Options::OnPttDsr(bool stat)
{
	if(ui.chbPttDtr->isChecked())
		emit PttChanged(stat);
}

void Options::OnPttCts(bool stat)
{
	if(ui.chbPttRts->isChecked())
		emit PttChanged(stat);
}

void Options::soundChanged(int val)
{
	emit SoundCardOptChanged();
}

void Options::soundVacChanged(int val)
{
	if(ui.chbVacEnable->isChecked())
		emit SoundCardOptChanged();
}

void Options::soundDrvChanged(int val)
{
	disconnect(ui.cbPaIn,  SIGNAL(currentIndexChanged(int)), this, SLOT(soundChanged(int)));
	disconnect(ui.cbPaOut, SIGNAL(currentIndexChanged(int)), this, SLOT(soundChanged(int)));
	emit driverChanged(val);
	emit SoundCardOptChanged();
	connect(ui.cbPaIn,  SIGNAL(currentIndexChanged(int)), this, SLOT(soundChanged(int)));
	connect(ui.cbPaOut, SIGNAL(currentIndexChanged(int)), this, SLOT(soundChanged(int)));
}

void Options::soundVacDrvChanged(int val)
{
	if(ui.chbVacEnable->isChecked())
	{
		disconnect(ui.cbPaVacIn,  SIGNAL(currentIndexChanged(int)), this, SLOT(soundChanged(int)));
		disconnect(ui.cbPaVacOut, SIGNAL(currentIndexChanged(int)), this, SLOT(soundChanged(int)));
		emit driverVacChanged(val);
		emit SoundCardOptChanged();
		connect(ui.cbPaVacIn,  SIGNAL(currentIndexChanged(int)), this, SLOT(soundChanged(int)));
		connect(ui.cbPaVacOut, SIGNAL(currentIndexChanged(int)), this, SLOT(soundChanged(int)));
	}
	else
	{
		disconnect(ui.cbPaVacIn,  SIGNAL(currentIndexChanged(int)), this, SLOT(soundChanged(int)));
		disconnect(ui.cbPaVacOut, SIGNAL(currentIndexChanged(int)), this, SLOT(soundChanged(int)));
		emit driverVacChanged(val);
		connect(ui.cbPaVacIn,  SIGNAL(currentIndexChanged(int)), this, SLOT(soundChanged(int)));
		connect(ui.cbPaVacOut, SIGNAL(currentIndexChanged(int)), this, SLOT(soundChanged(int)));
	}
}

void Options::onEnableXvtrx(bool stat)
{
	ui.chbXvtrxEnable->setChecked(stat);
	ui.gbXvtrxOpt->setVisible(stat);
	ui.gbXvtrxSmCorr->setVisible(stat);
	emit XvtrxEnable(stat);
}

void Options::pttOpen(bool stat)
{
	ui.chbPttEnable->setChecked(stat);
	if(stat)
	{
        pPttPort->setBaudRate(BAUD9600);
        pPttPort->setDataBits(DATA_8);
        pPttPort->setStopBits(STOP_1);
        pPttPort->setParity(PAR_NONE);
        pPttPort->setFlowControl(FLOW_OFF);
        pPttPort->setTimeout(500);

		if(ui.cbPttPortName->currentIndex() < 8)
		{
            pPttPort->setPortName(ui.cbPttPortName->currentText());
            pPttPort->open(QIODevice::ReadWrite);
		}
		else
		{
            pPttPort->setPortName("\\\\.\\" + ui.cbPttPortName->currentText());
            pPttPort->open(QIODevice::ReadWrite);
		}
		if(!pPttPort->isOpen())
		{
			ui.chbPttEnable->setChecked(false);
			QMessageBox msgBox;
			msgBox.setText(tr("Couldn't open PTT Com port!"));
			msgBox.exec();
			ui.cbPttPortName->setEnabled(true);
			ui.chbPttDtr->setVisible(false);
			ui.chbPttRts->setVisible(false);
			return;
		}
		ui.cbPttPortName->setEnabled(false);
		ui.chbPttDtr->setVisible(true);
		ui.chbPttRts->setVisible(true);
	}
	else
	{
        pPttPort->close();
		ui.chbPttEnable->setChecked(false);
		ui.cbPttPortName->setEnabled(true);
		ui.chbPttDtr->setVisible(false);
		ui.chbPttRts->setVisible(false);
	}
}

// External Key: the port of the list (OFF = closed). Another port selected: the old one is
// closed first.
void Options::keyOpen(bool stat)
{
	if(pKeyPort->isOpen())
		pKeyPort->close();
	if(!stat || ui.cbKeyPortName->currentIndex() <= 0)
		return;
	pKeyPort->setBaudRate(BAUD9600);
	pKeyPort->setDataBits(DATA_8);
	pKeyPort->setStopBits(STOP_1);
	pKeyPort->setParity(PAR_NONE);
	pKeyPort->setFlowControl(FLOW_OFF);
	pKeyPort->setTimeout(1);
#ifdef Q_OS_WIN
	pKeyPort->setPortName("\\\\.\\" + ui.cbKeyPortName->currentText());	// works for COM1..COM256
#else
	pKeyPort->setPortName(ui.cbKeyPortName->currentText());
#endif
	pKeyPort->open(QIODevice::ReadWrite);
	if(!pKeyPort->isOpen())
	{
		QMessageBox msgBox;
		msgBox.setText(tr("Couldn't open External Key Com port %1!").arg(ui.cbKeyPortName->currentText()));
		msgBox.exec();
		ui.cbKeyPortName->blockSignals(true);
		ui.cbKeyPortName->setCurrentIndex(0);		// back to OFF
		ui.cbKeyPortName->blockSignals(false);
	}
}

void Options::OnKeyDsr(bool stat)
{
	if(pKeyPort->isOpen())
	{
		if(ui.cbKeyPttLine->currentIndex() == 1)
			emit PttChanged(stat);
		if(ui.cbKeyKeyLine->currentIndex() == 1)
			emit KeyChanged(stat);
	}
}

void Options::OnKeyCts(bool stat)
{
	if(pKeyPort->isOpen())
	{
		if(ui.cbKeyPttLine->currentIndex() == 2)
			emit PttChanged(stat);
		if(ui.cbKeyKeyLine->currentIndex() == 2)
			emit KeyChanged(stat);
	}
}

void Options::OnSdrType(int Type)
{
	ui.cbSdrType->setCurrentIndex(Type);
	//ui.swSdrType->setCurrentIndex(Type);
}

void Options::openWaveDir()
{
	QString path = QFileDialog::getExistingDirectory(0, tr("Save Directory"), pathDefaultWaveIQ, QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks);
	if(path.isEmpty())
	{
		QDir dir;
		if(dir.exists(pathDefaultWaveIQ))
			return;
		QMessageBox msgBox;
		msgBox.setText("Wave file location:\n" + QDir::homePath());
		msgBox.exec();
		pathDefaultWaveIQ = QDir::homePath() + "/";
	}
	else
		pathDefaultWaveIQ = path + "/";
	ui.lbWavePathIQ->setText(pathDefaultWaveIQ);
	emit wavePathChanged(pathDefaultWaveIQ);
}

void Options::viewLocationLogFile()
{
    QDesktopServices::openUrl(QUrl::fromLocalFile(QDir::homePath() + "/MicronSDR"));
}

void Options::onSdrTypeChanged(int index)
{
	QString path = ui.cbSdrType->itemData(index).toString();
	emit SdrPluginChanged(path);
}



// The Spots page (the last one): the spots of the network on the panorama, as SDROxide - the DX
// cluster (telnet), POTA, SOTA, PSK Reporter; how they are drawn. The main window fills the
// widgets from SpotNet (Options.ini, group Spots) and applies their changes.
void Options::buildSpotsPage()
{
	pageSpots = new QWidget(ui.SwMain);
	ui.SwMain->addWidget(pageSpots);
	{
		QListWidgetItem *last = ui.LwOptions->item(ui.LwOptions->count() - 1);
		QListWidgetItem *it = new QListWidgetItem(pageIcon("spots"), "Spots");
		if(last)
		{
			it->setFont(last->font());
			if(last->data(Qt::TextAlignmentRole).isValid())	// the items of the form have none: the view centres
				it->setTextAlignment(Qt::Alignment(last->textAlignment()));
			it->setSizeHint(last->sizeHint());
		}
		ui.LwOptions->addItem(it);
	}
	QFont small;
	small.setPointSize(qMax(6, small.pointSize() - 1));

	// the DX cluster
	QGroupBox *gc = new QGroupBox("DX cluster", pageSpots);
	gc->setGeometry(5, 0, 290, 275);
	chbSpCluster = new QCheckBox("Connected", gc);
	chbSpCluster->setGeometry(10, 18, 100, 20);
	chbSpCluster->setToolTip("The spots of a DX cluster node (telnet) on the panorama");
	QLabel *l = new QLabel("Node:", gc);
	l->setGeometry(10, 44, 50, 22);
	cbSpHost = new QComboBox(gc);
	cbSpHost->setGeometry(60, 44, 150, 22);
	cbSpHost->setEditable(true);
	cbSpHost->addItems(QStringList() << "dxc.ve7cc.net" << "dxc.nc7j.com" << "dxspider.co.uk" << "dx.k3lr.com"
	                                 << "w3lpl.net" << "telnet.reversebeacon.net");
	cbSpHost->setToolTip("The host name of the node (the list: some well known ones; type another one)");
	sbSpPort = new QSpinBox(gc);
	sbSpPort->setGeometry(215, 44, 65, 22);
	sbSpPort->setRange(1, 65535);
	sbSpPort->setValue(23);
	sbSpPort->setToolTip("Its port (23, 7300, 7373, 8000 - as the node says; RBN: 7000 CW / RTTY, 7001 FT8 / FT4)");
	l = new QLabel("Login:", gc);
	l->setGeometry(10, 70, 50, 22);
	leSpLogin = new QLineEdit(gc);
	leSpLogin->setGeometry(60, 70, 120, 22);
	leSpLogin->setPlaceholderText("my call");
	leSpLogin->setToolTip("The callsign sent at the login prompt of the node (empty: my call of the FTX / JS8 window)");
	l = new QLabel("Commands after the login (one a line):", gc);
	l->setGeometry(10, 96, 270, 18);
	pteSpCmds = new QPlainTextEdit(gc);
	pteSpCmds->setGeometry(10, 114, 270, 64);
	pteSpCmds->setPlaceholderText("e.g.  set/ft8   set/skimmer   set/filter ...");
	pteSpCmds->setToolTip("Sent to the node after the login: its filters (bands, modes, spotters)");
	pbSpConnect = new QPushButton("Connect", gc);
	pbSpConnect->setGeometry(200, 184, 80, 24);
	pbSpConnect->setToolTip("Connect to the node with these settings (again)");
	lbSpCluster = new QLabel("DX cluster: off", gc);
	lbSpCluster->setGeometry(10, 212, 270, 56);
	lbSpCluster->setWordWrap(true);
	lbSpCluster->setAlignment(Qt::AlignLeft | Qt::AlignTop);
	lbSpCluster->setFont(small);

	// the feeds and the drawing
	QGroupBox *gf = new QGroupBox("Spots", pageSpots);
	gf->setGeometry(300, 0, 290, 275);
	chbSpPota = new QCheckBox("POTA activators", gf);
	chbSpPota->setGeometry(10, 18, 130, 20);
	chbSpPota->setToolTip("Parks On The Air: the activators now (api.pota.app, every minute)");
	chbSpSota = new QCheckBox("SOTA", gf);
	chbSpSota->setGeometry(145, 18, 70, 20);
	chbSpSota->setToolTip("Summits On The Air: the last 50 spots (api-db2.sota.org.uk, every minute)");
	chbSpPsk = new QCheckBox("PSK Reporter (the band of the receiver)", gf);
	chbSpPsk->setGeometry(10, 38, 270, 20);
	chbSpPsk->setToolTip("The stations heard on the band of the receiver in the last 15 min (retrieve.pskreporter.info,\n"
	                     "every 5 min as it asks): the strongest report of each");
	lbSpFeeds = new QLabel("Feeds: off", gf);
	lbSpFeeds->setGeometry(10, 58, 270, 30);
	lbSpFeeds->setWordWrap(true);
	lbSpFeeds->setAlignment(Qt::AlignLeft | Qt::AlignTop);
	lbSpFeeds->setFont(small);
	chbSpShow = new QCheckBox("Show the spots on the panorama", gf);
	chbSpShow->setGeometry(10, 92, 270, 20);
	chbSpShow->setToolTip("Boxes with the callsigns at the bottom of the waterfall, a line from each to its signal\n"
	                      "(a click on a box tunes the receiver to it)");
	l = new QLabel("Max age:", gf);
	l->setGeometry(10, 116, 60, 22);
	sbSpMaxAge = new QSpinBox(gf);
	sbSpMaxAge->setGeometry(70, 116, 70, 22);
	sbSpMaxAge->setRange(1, 240);
	sbSpMaxAge->setValue(15);
	sbSpMaxAge->setSuffix(" min");
	sbSpMaxAge->setToolTip("Older spots are not shown; in the last quarter of it they fade out");
	l = new QLabel("Lanes:", gf);
	l->setGeometry(155, 116, 45, 22);
	sbSpLanes = new QSpinBox(gf);
	sbSpLanes->setGeometry(200, 116, 50, 22);
	sbSpLanes->setRange(1, 10);
	sbSpLanes->setValue(5);
	sbSpLanes->setToolTip("The rows of boxes from the bottom of the waterfall up; a spot that would need more: not shown");
	l = new QLabel("Size:", gf);
	l->setGeometry(10, 142, 60, 22);
	cbSpSize = new QComboBox(gf);
	cbSpSize->setGeometry(70, 142, 90, 22);
	cbSpSize->addItems(QStringList() << "Small" << "Medium" << "Large");
	cbSpSize->setCurrentIndex(1);
	cbSpSize->setToolTip("The size of the boxes and their text");
	chbSpSetMode = new QCheckBox("A click sets the mode of the spot too", gf);
	chbSpSetMode->setGeometry(10, 168, 270, 20);
	chbSpSetMode->setToolTip("CW -> CW, SSB -> LSB below 10 MHz / USB above, FT8 / FT4 / JS8 / PSK / RTTY ... -> DIGU,\n"
	                         "AM, FM; no mode in the spot: the mode stays");
	l = new QLabel("Colours:", gf);
	l->setGeometry(10, 196, 60, 22);
	const char *names[4] = { "DX", "POTA", "SOTA", "PSK" };
	for(int k = 0; k < 4; k++)
	{
		pbSpColor[k] = new QPushButton(names[k], gf);
		pbSpColor[k]->setGeometry(70 + k*52, 196, 48, 22);
		pbSpColor[k]->setToolTip(QString("The colour of the %1 spots (a click: choose)").arg(names[k]));
	}
	pbSpColorDef = new QPushButton("Default colours", gf);
	pbSpColorDef->setGeometry(70, 224, 120, 22);

	// all the page icons in one row without a scroll bar: the window as wide as the row
	ui.LwOptions->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	ui.LwOptions->doItemsLayout();
	int need = 0;
	for(int i = 0; i < ui.LwOptions->count(); i++)
	{
		const QRect r = ui.LwOptions->visualItemRect(ui.LwOptions->item(i));
		need = qMax(need, r.right() + 1);
	}
	if(need <= 0)
		need = ui.LwOptions->count() * 52;
	const int w = qMax(600, need + ui.LwOptions->spacing() + 2*ui.LwOptions->frameWidth() + 8);
	ui.LwOptions->setMaximumWidth(w - 4);
	ui.LwOptions->setGeometry(2, 2, w - 4, ui.LwOptions->height());
	setMinimumWidth(w);
	setMaximumWidth(w);
	resize(w, height());
}
