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

#include "About.h"
#include "Version.h"
#include "Theme.h"
#include <QPixmap>
#include <QMouseEvent>

// the mouse position on the screen (Qt 6: globalPosition(); globalPos() is deprecated there)
static inline QPoint mouseGlobalPos(const QMouseEvent *e)
{
	return e->globalPosition().toPoint();
}

About::About(QWidget *parent)
    : QWidget(parent)
{
	ui.setupUi(this);
	this->setWindowFlags(Qt::FramelessWindowHint);
	setProperty("micronCaption", false);		// Frameless (v316): the shadow; the title bar is its own
	// the look: styles/about.qss with the colours of the theme (v308; was in About.ui)
	setStyleSheet(Theme::styleSheet(":/styles/about.qss"));
	// the logo (the round badge of the program icon), sharp on high-DPI screens as well
	const qreal dpr = devicePixelRatioF();
	QPixmap logo = QPixmap(":images/about_logo.png").scaled(int(112 * dpr), int(112 * dpr),
		Qt::KeepAspectRatio, Qt::SmoothTransformation);
	logo.setDevicePixelRatio(dpr);
	ui.lbLogo->setPixmap(logo);
	ui.lbVersion->setText(QString("Build %1, %2").arg(MICRON_BUILD).arg(__DATE__));
	// the program is a modified version of ExpertSDR (GPL v3): its authors and the parts of
	// others it uses are named here
	ui.lbCredits->setText(
		"<p style='margin-top:6px'>Based on <b>ExpertSDR</b> A2.1 (OpenExpertSDR),<br>"
		"&copy; 2012 Expert Electronics, Valery Mikhaylovsky.</p>"
		"<p style='margin-top:6px'>Also uses:<br>"
		"&bull; WDSP &mdash; Warren Pratt, NR0V<br>"
		"&bull; the receiver in the manner of QUISK &mdash; Jim Ahlstrom, N2ADR<br>"
		"&bull; FT8 / FT4 / WSPR decoders of WSJT-X &mdash; Joe Taylor, K1JT, and the WSJT-X team<br>"
		"&bull; the JS8 decoder of JS8Call &mdash; Jordan Sherer, KN4CRD; Allan Bazinet, W6BAZ<br>"
		"&bull; FreeDV, codec2, RADE &mdash; David Rowe, VK5DGR, and the FreeDV team<br>"
		"&bull; Opus, FFTW, PortAudio, ggmorse, ONNX Runtime, Qt</p>"
		"<p style='margin-top:6px'>Free software: GNU General Public License, version 3 or later.<br>"
		"It comes with ABSOLUTELY NO WARRANTY.</p>");
	connect(ui.pbClose, SIGNAL(clicked()), this, SLOT(OnClose()));
}

void About::OnClose()
{
	close();
}

void About::mouseMoveEvent(QMouseEvent *event)
{
    if (event->buttons() & Qt::LeftButton)
    {
        move(mouseGlobalPos(event) - dragPosition);
        event->accept();
    }
}

void About::mousePressEvent(QMouseEvent *event)
{
    if (event->buttons() == Qt::LeftButton)
    {
    	dragPosition = mouseGlobalPos(event) - frameGeometry().topLeft();
        event->accept();
    }
}
