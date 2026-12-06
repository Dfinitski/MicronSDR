/*
 * rgl.h - the drawing of the panorama on QRhi (Direct3D 11 on Windows, OpenGL / Metal / Vulkan
 * elsewhere). Qt 6 has no QGLWidget, and a QOpenGLWidget forces the whole window onto OpenGL.
 *
 * rgl::Context records the draws of a frame on the CPU (triangles, lines and round dots for the
 * antialiased line shader, vertex arrays, textured quads, custom QRhi draws such as the waterfall
 * WfRhi) and submits them in one render pass. The panorama code draws with its explicit API (see
 * "the explicit drawing API" below): the panorama's normalised coordinates, colours as QColor,
 * widths in widget pixels, the drawing state (blending, depth test, depth write) as a struct.
 * RglWidget (a QRhiWidget) calls initializeGL / resizeGL / paintGL of the panorama (the names of
 * the old QGLWidget, kept) and draws the recorded frame in render().
 *
 * Until v286 this was an emulation of the legacy OpenGL 1.x calls (immediate mode, matrix stacks,
 * display lists, selection); the panorama no longer makes gl* calls and that part is gone (v287).
 * The GL types and constants (GLuint, GL_TRIANGLES, ...) are still used inside as names.
 *
 * This file is part of MicronSDR (GPL-3).
 */
#ifndef RGL_H
#define RGL_H

#include <QtGlobal>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif
#include <QtGui/qopengl.h>		// the GL types and constants (used as names; no GL calls are made)
#include <QRhiWidget>
#include <QImage>
#include <QPixmap>
#include <QColor>
#include <QRectF>
#include <QPointF>
#include <QSize>
#include <QHash>
#include <QByteArray>
#include <QVector>
#include <functional>
#include <cmath>
#include <vector>

class QRhi;
class QRhiTexture;
class QRhiSampler;
class QRhiShaderResourceBindings;
class QRhiGraphicsPipeline;
class QRhiBuffer;
class QRhiCommandBuffer;
class QRhiRenderTarget;
class QRhiResourceUpdateBatch;
class QRhiViewport;

namespace rgl {

class Context
{
public:
	Context();
	~Context();

	// --- the explicit drawing API ---
	// Coordinates: the panorama's normalised coordinates (x, y from -1 to 1, y up), depth z from
	// -1 (near) to 1 (far); colours QColor; widths and sizes in widget pixels (times the display
	// scale inside). The drawing state: blending (alpha: src * a + dst * (1 - a)), the depth
	// test (LESS) and the depth write - the panorama's defaults: all on.
	struct DrawState { bool blend = true, depthTest = true, depthWrite = true; };
	DrawState drawState() const { return ds; }
	void setDrawState(const DrawState &s) { ds = s; }
	void setBlend(bool on) { ds.blend = on; }
	void setDepthTest(bool on) { ds.depthTest = on; }
	void setDepthWrite(bool on) { ds.depthWrite = on; }
	void fillTri(QPointF a, QPointF b, QPointF c, double z, const QColor &col);
	void fillQuad(const QPointF p[4], double z, const QColor &col);				// p[0..3] in order
	void fillQuad(const QPointF p[4], double z, const QColor c[4]);
	void fillRect(double x0, double y0, double x1, double y1, double z, const QColor &col);
	// a vertical gradient: c0 at y0, c1 at y1
	void fillRectV(double x0, double y0, const QColor &c0, double x1, double y1, const QColor &c1, double z);
	// lines: width in widget pixels; smooth = antialiased (GL_LINE_SMOOTH); stipple: 16-bit pattern,
	// one bit per pixel (0xFFFF solid)
	void line(QPointF a, QPointF b, double z, const QColor &col, double width = 1.0, bool smooth = false,
	          quint16 stipple = 0xFFFF);
	void polyline(const QPointF *p, int n, double z, const QColor &col, double width = 1.0, bool smooth = false,
	              bool closed = false, quint16 stipple = 0xFFFF);
	void point(QPointF p, double z, const QColor &col, double size);	// a round dot
	// vertex arrays: n vertices of 3 floats (x, y, z) every vStride floats; colours rgba (4 bytes
	// every cStride bytes) or none (col); strip = triangle strip, lineStrip / lines = lines
	enum ArrayPrim { TriStrip, LineStrip, Lines };
	void arrays(ArrayPrim prim, const float *xyz, int vStride, const quint8 *rgba, int cStride, int n,
	            const QColor &col, double width = 1.0, bool smooth = false);
	// textures: RGBA8, row 0 = the first row of the data = v 0
	GLuint texNew();
	void texImage(GLuint id, int w, int h, const void *rgba);	// rgba null: zeros
	void texImage(GLuint id, const QImage &img);				// as it is (no flip), RGBA8888
	void texRows(GLuint id, int x, int y, int w, int h, const void *rgba);
	void texSampling(GLuint id, bool linear, bool repeat = false);
	void texSampling(GLuint id, bool linMin, bool linMag, bool repeat);
	void texDelete(GLuint id);
	QSize texSize(GLuint id) const;
	// a textured rectangle: (x0, y0) gets (u0, v0), (x1, y1) gets (u1, v1); the texel times tint
	void texRect(GLuint tex, double x0, double y0, double x1, double y1, double z,
	             double u0, double v0, double u1, double v1, const QColor &tint = Qt::white);
	void texQuad(GLuint tex, const QPointF p[4], const QPointF uv[4], double z, const QColor &tint = Qt::white);
	double devicePixelRatio() const { return dpr; }
	int targetWidth() const { return pxW; }			// the render target, pixels
	int targetHeight() const { return pxH; }

	// --- the frame ---
	void beginFrame(int pixelW, int pixelH);		// clears the recorded draws
	void setDevicePixelRatio(double d) { dpr = (d > 0.1) ? d : 1.0; }
	bool hasFrame() const { return frameValid; }	// a recorded frame that submit can draw again
	// a draw of its own inside the frame, at this place of the draw order: prepare (resource
	// updates, before the pass) and draw (in the pass) are called by submit
	typedef std::function<void(QRhi *, QRhiResourceUpdateBatch *, QRhiRenderTarget *, int)> PrepareFn;
	typedef std::function<void(QRhiCommandBuffer *, const QRhiViewport &)> DrawFn;
	void custom(PrepareFn prepare, DrawFn draw);
	// called when the QRhi goes (the owner of custom draws releases its objects)
	void setReleaseHook(void *owner, std::function<void()> f) { releaseHooks.insert(owner, std::move(f)); }
	void removeReleaseHook(void *owner) { releaseHooks.remove(owner); }
	// the recorded frame to the screen: uploads into u, then the pass on cb
	void submit(QRhiCommandBuffer *cb, QRhiRenderTarget *rt, QRhiResourceUpdateBatch *u, int sampleCount);
	void setRhi(QRhi *r);						// a new QRhi: the GPU objects are made again
	void releaseRhi();							// the QRhi goes: its objects go, the CPU copies stay
	QRhi *rhi() const { return r; }

private:
	// textures (the ids of texNew)
	void genTextures(int n, GLuint *ids);
	void deleteTextures(int n, const GLuint *ids);
	void texParameter(GLenum pname, GLint value);		// of boundTex
	void texImage2D(int w, int h, const void *rgba);	// of boundTex
	void texSubImage2D(int x, int y, int w, int h, const void *rgba);
	struct Vtx { float pos[4]; quint8 col[4]; float uv[2]; };	// 28 bytes
	struct Tex
	{
		int w = 0, h = 0;
		QByteArray data;
		bool linMin = true, linMag = true, repS = true, repT = true;	// GL defaults: REPEAT
		int dirtyY0 = 0, dirtyY1 = 0;			// rows to upload
		bool full = true;						// the whole image to upload (new / resized)
		bool samplerDirty = true;
		QRhiTexture *rt = nullptr;
		QRhiSampler *rs = nullptr;
		QRhiShaderResourceBindings *srb = nullptr;
	};
	struct Cmd { quint32 key; GLuint tex; int first; int count; };
	struct CVtx { double clip[4]; double col[4]; double uv[2]; };

	void flushPrim(GLenum mode, const std::vector<CVtx> &v);
	void emitTri(const CVtx &a, const CVtx &b, const CVtx &c);
	void emitLine(const CVtx &a, const CVtx &b, double &stipPos);
	void emitPoint(const CVtx &a);
	void pushVtx(const double clip[4], const double col[4], const double uv[2]);
	quint32 stateKey() const;
	void beginPrim();							// the state key and texture of the next vertices
	quint32 primKey = 0;
	GLuint primTex = 0;
	bool drawArraysNative(GLenum mode, int first, int count);
	void emitLinesGpu(GLenum mode, const std::vector<CVtx> &v);
	// line width / point size in pixels of the render target: GL pixels are the widget's
	// (logical) pixels, times the device pixel ratio (Windows display scale); a line that is not
	// smooth gets whole pixels (sharp at 125 % / 150 %)
	double lineWidthPx() const { const double w = qMax(1.0, lineW)*dpr; return lineSmooth ? w : qMax(1.0, std::floor(w + 0.5)); }
	double lineHalfWidth() const { return lineWidthPx()*0.5; }
	double pointSizePx() const { return qMax(1.0, pointS*dpr); }
	double dpr = 1.0;
	// the flags of the line shader: 1 blending, 2 smooth (coverage), 4 round point, 8 on the pixel grid
	float lineFlags(bool point, bool snap) const
		{ return (float)((blend ? 1 : 0) | ((lineSmooth || point) ? 2 : 0) | (point ? 4 : 0) | (snap ? 8 : 0)); }
	bool textured() const;
	void toNdc(const CVtx &v, double out[3]) const;

	// the explicit API: its state, and the drawing state of the recorder it sets for one draw
	DrawState ds;
	struct ExDraw { bool textured = false; GLuint tex = 0; double width = 1.0; bool smooth = false;
	                quint16 stipple = 0xFFFF; double pointSize = 1.0; };
	void exEmit(GLenum mode, const std::vector<CVtx> &v, const ExDraw &d);
	static CVtx exV(double x, double y, double z, const QColor &c, double u = 0.0, double v = 0.0);
	// the drawing state of the recorder (set by exEmit / arrays for every draw)
	double curColor[4] = { 1, 1, 1, 1 };
	bool tex2d = false, blend = false, depthTest = false, stipple = false, depthWrite = true;
	bool lineSmooth = false;					// antialiased lines
	GLenum blendSrc = GL_ONE, blendDst = GL_ZERO;
	double lineW = 1.0, pointS = 1.0;
	int stipFactor = 1; unsigned short stipPattern = 0xFFFF;
	GLuint boundTex = 0;
	double clearCol[4] = { 0, 0, 0, 1 };		// the pass is cleared to black
	// the vertex array of arrays()
	int vaSize = 3; GLenum vaType = GL_FLOAT; int vaStride = 0; const void *vaPtr = nullptr;
	int caSize = 4; GLenum caType = GL_FLOAT; int caStride = 0; const void *caPtr = nullptr;
	// textures
	QHash<GLuint, Tex> texs;
	GLuint nextTex = 1;
	Tex white;									// untextured draws sample it
	// frame
	int pxW = 1, pxH = 1;
	std::vector<Vtx> verts;
	std::vector<Cmd> cmds;
	struct Custom { PrepareFn prepare; DrawFn draw; };
	std::vector<Custom> customs;
	QHash<void *, std::function<void()>> releaseHooks;
	bool frameValid = false;
	static const quint32 CUSTOM_KEY = 1u << 16;
	// GPU
	QRhi *r = nullptr;
	QRhiBuffer *vbuf = nullptr;
	QRhiBuffer *lineCorners = nullptr;			// the antialiased line shader
	QRhiBuffer *lineUbo = nullptr;
	QRhiShaderResourceBindings *lineSrb = nullptr;
	int vbufBytes = 0;
	QHash<quint32, QRhiGraphicsPipeline *> pipes;
	int pipesSamples = 0;
	void *pipesRpDesc = nullptr;
	QVector<quint32> pipesRpFmt;				// the render pass the pipelines are made for
	double corr[16];							// QRhi clip space correction (column-major)
	bool ensureTexture(Tex &t, QRhiResourceUpdateBatch *u);
	QRhiGraphicsPipeline *pipeline(quint32 key, QRhiRenderTarget *rt, int sampleCount);
	void releaseTex(Tex &t);
};

} // namespace rgl

// The panorama's widget on QRhi: initializeGL / resizeGL / paintGL (the names of the old QGLWidget)
// record the frame into ctx, render() submits it
class RglWidget : public QRhiWidget
{
public:
	explicit RglWidget(QWidget *parent = nullptr);
	~RglWidget() override;

	bool isValid() const { return glInitialized; }
	void updateGL() { fullFrame = true; update(); }
	// a redraw where only the custom draws change (the waterfall glide): the recorded frame is
	// drawn again, paintGL is not called
	void updateCustom() { update(); }

protected:
	virtual void initializeGL() {}
	virtual void resizeGL(int, int) {}
	virtual void paintGL() {}
	void initialize(QRhiCommandBuffer *cb) override;
	void render(QRhiCommandBuffer *cb) override;
	void releaseResources() override;
	rgl::Context ctx;

private:
	bool glInitialized = false;
	bool fullFrame = true;
	QSize lastSize;
};

#endif // RGL_H
