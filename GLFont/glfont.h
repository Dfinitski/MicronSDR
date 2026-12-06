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
 * Copyright (C) 2014 Tsukihime
 */

#ifndef GLFONT_H
#define GLFONT_H

#include "../GLCompat.h"
#include <QFont>

typedef struct {
	GLuint list;
	QRectF rect;				// glyph cell in the texture with a 1 px border (outline)
	int advance;				// pixels to the next glyph
} GL_glyph;

class GLFont
{
private:
	QWidget *parent;				// the panorama (its size in pixels)

	GLuint font_texture;
	GL_glyph glyphs[256];
	QFont tex_fnt;
	QFontMetrics *font_metrics;		// the font in the widget's (logical) pixels: width(), height()
	// the glyph atlas at the device pixel ratio (Windows display scale): one texel per screen
	// pixel, the text stays sharp at 125 % / 150 %; draw() works in screen pixels
	double dpr;
	QFont atlas_fnt;
	QFontMetrics *atlas_metrics;
	int px_font_descent;

	int calc_texture_side();
	bool outline;					// 1 px black outline around the glyphs
	QImage create_font_img(const QFont &fnt, int texture_side);
	GLuint create_font_texture(QImage &font_img);
	void fill_call_lists(int tex_side);

public:
	GLFont(QWidget *parent, const QFont &fnt, bool withOutline = true);
	~GLFont();
	void draw(GLfloat x, GLfloat y, GLfloat z, const QString &str);
	void draw(GLfloat x, GLfloat y, GLfloat z, const QString &str, const QColor &col);
	int width(const QString &str);
	int height();
	double devicePixelRatio() const { return dpr; }
};

#endif // GLFONT_H
