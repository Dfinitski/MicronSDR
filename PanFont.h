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
 * Copyright (C) 2014 Tsukihime (GLFont, the glyph atlas this class is made from)
 */

// PanFont: the texts of the panorama, drawn with the explicit drawing API (rgl::Context) from
// a glyph atlas - every glyph in its own cell with a 1 px outline, made for the display scale
// (one texel per screen pixel, placed on whole screen pixels: sharp text).

#ifndef PANFONT_H
#define PANFONT_H

#include "rgl.h"

#include <QFont>
#include <QFontMetrics>
#include <QRectF>
#include <QString>
#include <QColor>

class QWidget;

class PanFont
{
public:
	PanFont(QWidget *parent, rgl::Context *g, const QFont &fnt, bool withOutline = true);
	~PanFont();
	// the text with its baseline at (x, y) - the panorama's normalised coordinates; it is drawn
	// over everything (no depth test)
	void draw(double x, double y, const QString &str, const QColor &col = Qt::white);
	int width(const QString &str) const;		// widget pixels
	int height() const;
	double devicePixelRatio() const { return dpr; }

private:
	struct Glyph { QRectF rect; int advance; };	// the cell (with its 1 px border), pixels
	rgl::Context *g;
	QFont tex_fnt;								// the font in widget pixels: width(), height()
	QFontMetrics *font_metrics;
	double dpr;									// the atlas: the font times the display scale
	QFont atlas_fnt;
	QFontMetrics *atlas_metrics;
	bool outline;
	int px_font_descent;
	int side;
	GLuint tex;
	Glyph glyphs[256];
	int calcTextureSide() const;
	QImage makeAtlas();
};

#endif // PANFONT_H
