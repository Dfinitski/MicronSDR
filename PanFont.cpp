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

#include "PanFont.h"

#include <QPainter>
#include <QPen>
#include <QWidget>
#include <cmath>

// Glyph atlas: every glyph in its own cell, GLYPH_GAP pixels apart, so no glyph (with its
// outline and antialiasing) reaches into the cell of a neighbour; the cell taken for drawing is
// the glyph with a 1 px border (the outline) and is mapped texel to pixel
static const int GLYPH_GAP = 6;		// pixels between the glyph cells
static const int GLYPH_ROW = 4;		// extra pixels per row (outline above / below + gap)

// the fraction that puts a pixel coordinate on a whole pixel (GLFont trunc_delta)
static double truncDelta(double val)
{
	const double o = val - (int)val;
	if(o >= 0.5)
		return 1 - o;
	else if(o <= -0.5)
		return -1 - o;
	return -o;
}

PanFont::PanFont(QWidget *parent, rgl::Context *gfx, const QFont &fnt, bool withOutline)
	: g(gfx), outline(withOutline)
{
	tex_fnt = fnt;
	// grey antialiasing: ClearType (sub-pixel colours) does not belong in a texture
	tex_fnt.setStyleStrategy(QFont::StyleStrategy(QFont::PreferAntialias | QFont::NoSubpixelAntialias));
	font_metrics = new QFontMetrics(tex_fnt);

	dpr = parent ? parent->devicePixelRatioF() : 1.0;
	if(!(dpr > 0.1))
		dpr = 1.0;
	atlas_fnt = tex_fnt;
	if(dpr != 1.0)
	{
		if(tex_fnt.pointSizeF() > 0)
			atlas_fnt.setPointSizeF(tex_fnt.pointSizeF()*dpr);
		else if(tex_fnt.pixelSize() > 0)
			atlas_fnt.setPixelSize(qMax(1, qRound(tex_fnt.pixelSize()*dpr)));
	}
	atlas_metrics = new QFontMetrics(atlas_fnt);
	px_font_descent = atlas_metrics->descent() + 1;		// screen pixels

	side = calcTextureSide();
	tex = g->texNew();
	g->texSampling(tex, false, false);					// texel to pixel: nearest
	g->texImage(tex, makeAtlas());						// row 0 = the top of the image
}

PanFont::~PanFont()
{
	g->texDelete(tex);
	delete font_metrics;
	delete atlas_metrics;
}

int PanFont::calcTextureSide() const
{
	int rect_w = 0;
	const int rect_h = (atlas_metrics->height() + GLYPH_ROW) * 16 + GLYPH_GAP;
	for(int i = 0; i < 16; i++)
	{
		int w = GLYPH_GAP;
		for(int k = 0; k < 16; k++)
			w += atlas_metrics->horizontalAdvance(QChar(16 * i + k)) + GLYPH_GAP;
		rect_w = qMax(rect_w, w);
	}
	const int s = qMax(rect_h, rect_w);
	int p2 = 1;
	while(p2 < s)
		p2 *= 2;
	return p2;
}

QImage PanFont::makeAtlas()
{
	QImage img(side, side, QImage::Format_ARGB32_Premultiplied);
	img.fill(Qt::transparent);
	QPainter p(&img);
	p.setFont(atlas_fnt);
	p.setRenderHint(QPainter::TextAntialiasing, true);
	const int ch_h = atlas_metrics->height();
	for(int i = 0; i < 16; i++)
	{
		const int rowTop = GLYPH_GAP/2 + i * (ch_h + GLYPH_ROW);	// the cell starts here (1 px border)
		int pos_x = GLYPH_GAP;
		for(int k = 0; k < 16; k++)
		{
			const unsigned char idx = 16 * i + k;
			const QChar ch(idx);
			const int ch_w = atlas_metrics->horizontalAdvance(ch);
			// the cell: the glyph area (ch_w x ch_h) and 1 px around it for the outline
			glyphs[idx].rect = QRectF(pos_x - 1, rowTop, ch_w + 2, ch_h + 2);
			glyphs[idx].advance = ch_w;
			const int txt_x = pos_x;
			const int txt_y = rowTop + ch_h - atlas_metrics->descent();	// baseline
			if(outline)
			{
				p.setPen(QPen(Qt::black));
				for(int a = -1; a < 2; a++)
					for(int b = -1; b < 2; b++)
						p.drawText(txt_x + a, txt_y + b, ch);
			}
			p.setPen(QPen(Qt::white));
			p.drawText(txt_x, txt_y, ch);
			pos_x += ch_w + GLYPH_GAP;
		}
	}
	p.end();
	return img;
}

void PanFont::draw(double x, double y, const QString &str, const QColor &col)
{
	const int W = g->targetWidth(), H = g->targetHeight();
	if(W <= 0 || H <= 0 || str.isEmpty())
		return;
	// screen pixels from the centre; the pen on whole pixels (as GLFont placed it)
	const double sx = 2.0/W, sy = 2.0/H;
	double px = x/sx, py = y/sy - px_font_descent;
	px += truncDelta(px);
	py += truncDelta(py);

	const rgl::Context::DrawState saved = g->drawState();
	g->setDepthTest(false);						// over everything
	const QByteArray latin = str.toLatin1();
	for(int i = 0; i < latin.size(); i++)
	{
		const Glyph &gl = glyphs[(unsigned char)latin.at(i)];
		const double pw = gl.rect.width(), ph = gl.rect.height();
		// the glyph area starts at the pen (bottom left), its border 1 px around it
		const double x0 = (px - 1)*sx, x1 = (px + pw - 1)*sx;
		const double y0 = (py - 1)*sy, y1 = (py + ph - 1)*sy;
		const double u0 = gl.rect.left()/side, u1 = (gl.rect.left() + pw)/side;
		const double vTop = gl.rect.top()/side, vBottom = (gl.rect.top() + ph)/side;
		g->texRect(tex, x0, y0, x1, y1, 0.0, u0, vBottom, u1, vTop, col);
		px += gl.advance;
	}
	g->setDrawState(saved);
}

int PanFont::width(const QString &str) const
{
	return font_metrics->horizontalAdvance(str);
}

int PanFont::height() const
{
	return font_metrics->height();
}

