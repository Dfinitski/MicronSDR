/*
 * GLCompat.h - the parts of the old QGLWidget (Qt 4 / 5, gone in Qt 6) that the panorama uses,
 * on QOpenGLWidget (Qt 5.4 and newer, Qt 6): the texture upload of a QImage, the QColor of the
 * fixed-function pipeline, updateGL. The drawing code stays legacy OpenGL (compatibility
 * context, the default of QOpenGLWidget on desktop OpenGL). With Qt 6.7 and newer the same
 * calls go to QRhi (rgl.h).
 *
 * This file is part of MicronSDR (GPL-3, as the rest of the program).
 */
#ifndef GLCOMPAT_H
#define GLCOMPAT_H

// Qt 6.7 and newer: the panorama is drawn with QRhi (Direct3D 11 on Windows) through the GL
// emulation of rgl.h; QGLCompatWidget is then a QRhiWidget with the same calls
#include "rgl.h"

#ifdef MICRON_RGL

class QGLCompatWidget : public QGLRhiWidget
{
public:
	explicit QGLCompatWidget(QWidget *parent = nullptr) : QGLRhiWidget(parent) {}
};

inline QImage glCompatToGLFormat(const QImage &src) { return QGLRhiWidget::convertToGLFormat(src); }

#else // !MICRON_RGL: QOpenGLWidget with the legacy OpenGL calls

#include <QOpenGLWidget>
#include <QOpenGLContext>
#include <QImage>
#include <QPixmap>
#include <QColor>
#include <QRectF>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif
#include <GL/gl.h>

// QGLWidget::convertToGLFormat: RGBA bytes with straight (not premultiplied) alpha, the first row
// at the bottom (the GL texture origin) - as Qt 5 (Format_ARGB32, then flipped and swizzled)
inline QImage glCompatToGLFormat(const QImage &src)
{
	QImage img = src.convertToFormat(QImage::Format_RGBA8888);
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
	return img.flipped(Qt::Vertical);
#else
	return img.mirrored(false, true);
#endif
}

// QGLWidget::bindTexture(QImage, GL_TEXTURE_2D, GL_RGBA) without mipmaps: a new texture with the
// image, upside down and with straight alpha as Qt 5 made it; linear filtering (the callers set
// their own after it)
inline GLuint glCompatBindTexture(const QImage &image, GLenum target = GL_TEXTURE_2D, GLint format = GL_RGBA)
{
	if(image.isNull())
		return 0;
	const QImage img = glCompatToGLFormat(image);
	GLuint id = 0;
	glGenTextures(1, &id);
	glBindTexture(target, id);
	glTexParameteri(target, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
	glTexImage2D(target, 0, format, img.width(), img.height(), 0, GL_RGBA, GL_UNSIGNED_BYTE, img.constBits());
	return id;
}

// QGLWidget::qglColor / qglClearColor
inline void glCompatColor(const QColor &c)
{
	glColor4f(c.redF(), c.greenF(), c.blueF(), c.alphaF());
}
inline void glCompatClearColor(const QColor &c)
{
	glClearColor(c.redF(), c.greenF(), c.blueF(), c.alphaF());
}

// a QOpenGLWidget with the QGLWidget calls of the old panorama code
class QGLCompatWidget : public QOpenGLWidget
{
public:
	explicit QGLCompatWidget(QWidget *parent = nullptr) : QOpenGLWidget(parent) {}

	static QImage convertToGLFormat(const QImage &img) { return glCompatToGLFormat(img); }
	GLuint bindTexture(const QImage &img, GLenum target = GL_TEXTURE_2D, GLint format = GL_RGBA)
		{ return glCompatBindTexture(img, target, format); }
	GLuint bindTexture(const QPixmap &pix, GLenum target = GL_TEXTURE_2D, GLint format = GL_RGBA)
		{ return glCompatBindTexture(pix.toImage(), target, format); }
	void deleteTexture(GLuint id) { if(id) glDeleteTextures(1, &id); }
	void qglColor(const QColor &c) const { glCompatColor(c); }
	void qglClearColor(const QColor &c) const { glCompatClearColor(c); }
	// the frame goes to the screen after paintGL (QOpenGLWidget composes it): a redraw request
	void updateGL() { update(); }
	void swapBuffers() {}
	void setAutoBufferSwap(bool) {}
	// QGLWidget::drawTexture(QRectF, id, target): the texture on the rectangle in the current
	// coordinates - its top row at target.top(), the bottom row at target.bottom(); the texture
	// enable state and binding as before
	void drawTexture(const QRectF &r, GLuint id, GLenum target = GL_TEXTURE_2D)
	{
		const GLboolean wasOn = glIsEnabled(target);
		GLint was = 0;
		glGetIntegerv(GL_TEXTURE_BINDING_2D, &was);
		glEnable(target);
		glBindTexture(target, id);
		glBegin(GL_QUADS);
		glTexCoord2f(0.0f, 1.0f); glVertex2d(r.left(), r.top());
		glTexCoord2f(1.0f, 1.0f); glVertex2d(r.right(), r.top());
		glTexCoord2f(1.0f, 0.0f); glVertex2d(r.right(), r.bottom());
		glTexCoord2f(0.0f, 0.0f); glVertex2d(r.left(), r.bottom());
		glEnd();
		glBindTexture(target, was);
		if(!wasOn)
			glDisable(target);
	}
};

#endif // MICRON_RGL
#endif // GLCOMPAT_H
