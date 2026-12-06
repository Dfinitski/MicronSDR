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

#include "glfont.h"
#include <QPainter>
#include <QPen>
// Qt 6.7+: the gl* calls below go to the QRhi emulation of the panorama (rgl.h, the last include)
#define RGL_MACROS
#include "../rgl.h"

#define GL_CLAMP_TO_EDGE 0x812F

// Glyph atlas: every glyph in its own cell, GLYPH_GAP pixels apart, so no glyph (with its
// outline and antialiasing) reaches into the cell of a neighbour; the cell taken for drawing is
// the glyph with a 1 px border (the outline) and is mapped texel to pixel (no resampling: the
// text stays sharp and no stripes of neighbouring glyphs show at its edges)
static const int GLYPH_GAP = 6;		// pixels between the glyph cells
static const int GLYPH_ROW = 4;		// extra pixels per row (outline above / below + gap)

int GLFont::calc_texture_side()
{
	int rect_w = 0;
	int rect_h = (atlas_metrics->height() + GLYPH_ROW) * 16 + GLYPH_GAP;

	for(int i = 0; i < 16; i++)
	{
		int w = GLYPH_GAP;
		for(int k = 0; k < 16; k++)
			w += atlas_metrics->horizontalAdvance(QChar(16 * i + k)) + GLYPH_GAP;
		if(rect_w < w)
			rect_w = w;
	}

	int texture_side = (rect_h > rect_w) ? rect_h : rect_w;
	int texture_side_pow2 = 1;
	while(texture_side_pow2 < texture_side)
		texture_side_pow2 *= 2;
	return texture_side_pow2;
}

QImage GLFont::create_font_img(const QFont &fnt, int texture_side)
{
	QImage img(texture_side, texture_side, QImage::Format_ARGB32_Premultiplied);
	img.fill(Qt::transparent);

	QPainter p(&img);
	p.setFont(fnt);
	p.setRenderHint(QPainter::TextAntialiasing, true);

	const int ch_h = atlas_metrics->height();
	for(int i = 0; i < 16; i++)
	{
		const int rowTop = GLYPH_GAP/2 + i * (ch_h + GLYPH_ROW);	// the cell starts here (1 px border)
		int pos_x = GLYPH_GAP;
		for(int k = 0; k < 16; k++)
		{
			unsigned char idx = 16 * i + k;
			QChar ch(idx);
			int ch_w = atlas_metrics->horizontalAdvance(ch);

			// the cell: the glyph area (ch_w x ch_h) and 1 px around it for the outline
			glyphs[idx].rect = QRectF(pos_x - 1, rowTop, ch_w + 2, ch_h + 2);
			glyphs[idx].advance = ch_w;

			int txt_x = pos_x;
			int txt_y = rowTop + ch_h - atlas_metrics->descent();	// baseline

			// 1 px outline (optional: plain white text when off)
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

GLuint GLFont::create_font_texture(QImage &font_img)
{
	GLuint texture;
	QImage img = glCompatToGLFormat(font_img);

	glGenTextures(1, &texture);
	glBindTexture(GL_TEXTURE_2D, texture);
	// texel to pixel (the text is placed on whole pixels): nearest, no smearing
	glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, img.width(), img.height(), 0, GL_RGBA, GL_UNSIGNED_BYTE, img.bits());

	return texture;
}

void GLFont::fill_call_lists(int tex_side)
{
	for(int i = 0; i < 256; i++)
	{
		QRectF r = glyphs[i].rect;		// the cell with its 1 px border

		GLdouble px_w = r.width();
		GLdouble px_h = r.height();

		// exactly px_w x px_h texels onto px_w x px_h pixels (the image is upside down in GL)
		GLdouble ch_x1 = r.left() / tex_side;
		GLdouble ch_x2 = (r.left() + px_w) / tex_side;
		GLdouble ch_y1 = 1.0 - (r.top() + px_h) / tex_side;	// bottom of the cell
		GLdouble ch_y2 = 1.0 - r.top() / tex_side;				// top of the cell

		glyphs[i].list = glGenLists(1);

		glNewList(glyphs[i].list, GL_COMPILE);

		// the glyph area starts at (0, 0) (bottom left), the border 1 px around it
		glBegin(GL_QUADS);
		glTexCoord2d(ch_x1, ch_y1); glVertex2d(-1, -1);
		glTexCoord2d(ch_x1, ch_y2); glVertex2d(-1, px_h - 1);
		glTexCoord2d(ch_x2, ch_y2); glVertex2d(px_w - 1, px_h - 1);
		glTexCoord2d(ch_x2, ch_y1); glVertex2d(px_w - 1, -1);
		glEnd();

		glTranslated(glyphs[i].advance, 0, 0);

		glEndList();
	}
}

GLFont::GLFont(QWidget *parent, const QFont &fnt, bool withOutline)
{
	this->parent = parent;
	outline = withOutline;
	tex_fnt = fnt;
	// grey antialiasing: ClearType (sub-pixel colours) does not belong in a texture
	tex_fnt.setStyleStrategy(QFont::StyleStrategy(QFont::PreferAntialias | QFont::NoSubpixelAntialias));

	font_metrics = new QFontMetrics(tex_fnt);

	// the atlas font: the same font scaled by the device pixel ratio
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

	px_font_descent = atlas_metrics->descent() + 1;		// screen pixels (as draw works)

	int texture_side = calc_texture_side();
	QImage img = create_font_img(atlas_fnt, texture_side);
	font_texture = create_font_texture(img);
	fill_call_lists(texture_side);
}

GLFont::~GLFont()
{
	// the GL objects only with a current context (at exit it may be gone: they go with it)
#ifdef MICRON_RGL
	if(true)						// rgl: the objects are CPU side, always there
#else
	if(QOpenGLContext::currentContext())
#endif
	{
		glDeleteTextures(1, &font_texture);
		for(int i = 0; i < 256; i++)
		{
			glDeleteLists(glyphs[i].list, 1);
		}
	}
	delete font_metrics;
	delete atlas_metrics;
}

void GLFont::draw(GLfloat x, GLfloat y, GLfloat z, const QString &str)
{
	draw(x, y, z, str, Qt::white);
}

inline double trunc_delta(double val)
{
	double o = val - (int)val;

	if(o >= 0.5)
	{
		return 1 - o;
	}
	else if(o <= -0.5)
	{
		return -1 - o;
	}
	else
	{
		return -o;
	}
}

void GLFont::draw(GLfloat x, GLfloat y, GLfloat z, const QString &str, const QColor &col)
{
	GLdouble old_col[4];
	glGetDoublev(GL_CURRENT_COLOR, &old_col[0]);

	glColor4f(col.redF(), col.greenF(), col.blueF(), col.alphaF());

	// one unit = one screen pixel (the widget's pixels times the device pixel ratio)
	GLdouble screen_scale_x = 2.0 / (parent->width()*dpr);
	GLdouble screen_scale_y = 2.0 / (parent->height()*dpr);

	glMatrixMode(GL_MODELVIEW);
	glPushMatrix();

	glEnable(GL_TEXTURE_2D);
	glEnable(GL_ALPHA_TEST);

	//glTexEnvf(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
	glBindTexture(GL_TEXTURE_2D, font_texture);
	//----------------------
	glTranslated(x, y, z);

	// some magic for scaling
	// font dont be scale
	GLdouble matrix[4][4];
	glGetDoublev(GL_MODELVIEW_MATRIX, &matrix[0][0]);

	GLdouble current_scale_x = matrix[0][0];
	GLdouble current_scale_y = matrix[1][1];

	GLdouble scale_x = screen_scale_x/current_scale_x;
	GLdouble scale_y = screen_scale_y/current_scale_y;

	glScaled(scale_x, scale_y, 1);

	glTranslated(0, -px_font_descent, 0);

	// pixel padding
	glGetDoublev(GL_MODELVIEW_MATRIX, &matrix[0][0]);
	GLdouble px_x = matrix[3][0] / matrix[0][0];
	GLdouble px_y = matrix[3][1] / matrix[1][1];

	GLdouble dx = trunc_delta(px_x);
	GLdouble dy = trunc_delta(px_y);

	glTranslated(dx, dy, 0);
	// end pix pad

	glDisable(GL_DEPTH_TEST);
	for(int i = 0; i < str.size(); i++)
	{
//		int ch = (int)str.toAscii().at(i);
        int ch = (int)str.toLatin1().at(i);
		glCallList(glyphs[ch].list);
	}
	glEnable(GL_DEPTH_TEST);

	//----------------------
	glDisable(GL_ALPHA_TEST);
	glDisable(GL_TEXTURE_2D);
	glPopMatrix();

	glColor4dv(&old_col[0]);
}

int GLFont::width(const QString &str)
{
	return font_metrics->horizontalAdvance(str);
}

int GLFont::height()
{
	return font_metrics->height();
}
