/*
 * PanRhi.h - the new panorama of MicronSDR (Qt 6): spectrum and waterfall drawn with QRhi
 * (Direct3D 11 on Windows, OpenGL / Metal / Vulkan elsewhere).
 *
 * The waterfall follows AetherSDR (https://github.com/ten9876/AetherSDR, GPL-3,
 * src/gui/SpectrumWidget.cpp and resources/shaders/texturedquad_rowframes.frag):
 *  - one ring texture; a new row is one texture row, nothing is moved on the CPU;
 *  - every row keeps the frequency range it was made for and is remapped into the view;
 *  - smooth scroll: after new rows the picture glides by their height over the measured row
 *    interval (a 16 ms timer redraws while it moves) instead of jumping;
 *  - cubic B-spline between rows: the same sharpness at every phase of the glide.
 * The spectrum: an antialiased line (geometry with an edge coordinate) over a gradient fill.
 * The grid and the texts: a QPainter picture, redrawn only when they change, laid on top.
 *
 * Step 2a: the widget takes the spectrum and the coloured waterfall lines that the old
 * panorama (Panarama) makes, so both show the same thing and can be compared.
 *
 * This file is part of MicronSDR (GPL-3).
 */
#ifndef PANRHI_H
#define PANRHI_H

#include <QtGlobal>
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
#define MICRON_HAVE_PANRHI 1

#include <QRhiWidget>
#include <QElapsedTimer>
#include <QImage>
#include <QVector>
#include <QByteArray>
#include <QColor>
#include <rhi/qrhi.h>

class QTimer;

class PanRhi : public QRhiWidget
{
	Q_OBJECT
public:
	explicit PanRhi(QWidget *parent = nullptr);
	~PanRhi() override;

	// the spectrum of the view: n points from f0 to f1 (Hz), dBm; the level range of the scale
	void setSpectrum(const float *dbm, int n, double f0Hz, double f1Hz, float minDbm, float maxDbm);
	// one waterfall line, RGBA: the first dataN texels cover rowF0 .. rowF1 (Hz), the rest is
	// a strip of noise texels for the areas the row has no data for
	void addWaterfallLine(const uchar *rgba, int width, int dataN, double rowF0, double rowF1);
	// the share of the height the spectrum takes (the waterfall below it)
	void setSpectrumShare(double share);

protected:
	void initialize(QRhiCommandBuffer *cb) override;
	void render(QRhiCommandBuffer *cb) override;
	void releaseResources() override;
	void resizeEvent(QResizeEvent *e) override;

private:
	// waterfall ring
	static const int WF_W = 4096;
	static const int WF_H = 1024;
	struct PendingRow { QByteArray rgba; int row; };
	QVector<PendingRow> pendingRows;
	int    wfWriteRow = 0;
	int    wfValidRows = 0;
	float  wfDataFrac = 1.0f;
	double wfRefCenter = 0.0;       // the frame texture keeps row centres relative to this
	QVector<float> wfFrames;        // RGBA32F per row: centre - ref, width (Hz)
	QVector<double> wfCenters;      // the row centres, Hz
	bool   wfFramesFullUpload = true;
	bool   wfTexClear = true;

	// smooth scroll (AetherSDR waterfallScrollProgressRows / ...SampleOffsetUnit)
	QElapsedTimer scrollClock;
	float  scrollDistance = 1.0f;
	float  msPerRow = 100.0f;
	qint64 rowTimes[16];
	int    rowTimeCount = 0;
	int    rowTimeIdx = 0;
	QElapsedTimer clock;
	QTimer *scrollTimer = nullptr;
	float  scrollProgress() const;

	// spectrum
	QVector<float> spec;
	double viewF0 = 0.0, viewF1 = 0.0;
	float  levelMin = -140.0f, levelMax = -40.0f;
	double specShare = 0.4;
	QColor lineColor = QColor(255, 236, 140);
	QColor fillColor = QColor(64, 150, 255);

	// overlay (grid, texts)
	QImage overlay;
	bool   overlayDirty = true;
	double ovF0 = -1, ovF1 = -1;
	float  ovMin = 1, ovMax = 0;
	void   paintOverlay(const QSize &px, qreal dpr);

	// QRhi objects
	QRhi *r = nullptr;
	QRhiTexture *wfTex = nullptr;
	QRhiTexture *wfFrameTex = nullptr;
	QRhiSampler *wfSampler = nullptr;
	QRhiSampler *wfFrameSampler = nullptr;
	QRhiBuffer  *wfVbo = nullptr;
	QRhiBuffer  *wfUbo = nullptr;
	QRhiShaderResourceBindings *wfSrb = nullptr;
	QRhiGraphicsPipeline *wfPipe = nullptr;

	QRhiBuffer  *lineVbo = nullptr;
	int          lineVboBytes = 0;
	QRhiShaderResourceBindings *lineSrb = nullptr;
	QRhiGraphicsPipeline *linePipe = nullptr;

	QRhiTexture *ovTex = nullptr;
	QRhiSampler *ovSampler = nullptr;
	QRhiBuffer  *ovVbo = nullptr;
	QRhiShaderResourceBindings *ovSrb = nullptr;
	QRhiGraphicsPipeline *ovPipe = nullptr;

	QSize  rtSize;                  // render target size (pixels) the geometry was made for
	bool   geomDirty = true;
	QVector<float> lineVerts;
	void   buildLineGeometry(const QSize &px);
	void   ensureOverlayTexture(QRhiResourceUpdateBatch *u, const QSize &px);
	static QShader loadShader(const QString &name);
};

#endif // QT_VERSION >= 6.7
#endif // PANRHI_H
