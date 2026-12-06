/*
 * WfRhi.h - the waterfall of the panorama (Panarama) drawn with QRhi, after AetherSDR
 * (https://github.com/ten9876/AetherSDR, GPL-3, src/gui/SpectrumWidget.cpp and
 * resources/shaders/texturedquad_rowframes.frag), the same method as the preview (PanRhi):
 *  - one ring texture with the coloured lines that Panarama makes (its ring of
 *    IMAGE_LEN * WF_TEX_H_CNT lines, the same line numbers); a new line is one texture row;
 *  - every line keeps its frequency range (a frame texture: centre and width per row) and is
 *    remapped into the view in the shader; outside its range: its own noise strip;
 *  - smooth scroll: after new lines the picture glides by their height over the measured line
 *    interval instead of jumping (Panarama then redraws on its 17 ms ticks, replaying the
 *    rest of the frame - only the waterfall uniforms change);
 *  - a cubic B-spline between the lines: the same sharpness at every phase of the glide.
 * It is drawn inside the rgl frame of the panorama (rgl::Context::custom) at the place and depth
 * of the old waterfall quads, so everything drawn over the waterfall stays as it was.
 *
 * This file is part of MicronSDR (GPL-3).
 */
#ifndef WFRHI_H
#define WFRHI_H

#include "rgl.h"

#include <QElapsedTimer>
#include <QByteArray>
#include <QVector>
#include <vector>

class QRhiViewport;

class WfRhi
{
public:
	static const int W = 4096;					// texels per line (Panarama: WF_TEX_W_CNT * IMAGE_LEN)

	explicit WfRhi(int ringRows);
	~WfRhi();

	// line 'ring' of Panarama's ring (RGBA, 'width' texels: the first dataN cover f0 .. f1 Hz,
	// the rest is the noise strip); isNew: a new line (it is the newest one, the glide starts)
	void setRow(int ring, const uchar *rgba, int width, int dataN, double f0, double f1, bool isNew);
	// an empty line (no data: the floor colour)
	void clearRow(int ring);
	// the frame: the screen range (Hz at x = -1 and x = 1), the lines written so far, the
	// newest line, the area (GL coordinates of the panorama: x -1 .. 1, y top / bottom, depth z)
	// and its height in pixels
	void setFrame(double viewF0, double viewF1, int validRows, int newestRing,
	              float yTop, float yBot, float z, int areaPx);
	bool gliding() const;						// the picture still moves: redraw on the ticks

	// in the rgl frame (rgl::Context::custom)
	void prepare(QRhi *r, QRhiResourceUpdateBatch *u, QRhiRenderTarget *rt, int sampleCount);
	void draw(QRhiCommandBuffer *cb, const QRhiViewport &vp);
	void release();								// the QRhi goes

private:
	int H;										// ring rows
	QByteArray img;								// CPU copy of the ring, W x H RGBA
	std::vector<char> dirty;					// rows to upload
	int dirtyCount = 0;
	bool fullUpload = true;
	std::vector<float> frames;					// RGBA32F per row: centre - ref, width (Hz)
	std::vector<double> centers;
	double refCenter = 0.0;
	bool refValid = false;
	bool framesDirty = true;
	float dataFrac = (float)(4096 - 256)/4096;

	// frame
	double vF0 = 0.0, vF1 = 1.0;
	int valid = 0, newest = 0;
	float qTop = 0, qBot = -1, qZ = 0;
	int qPx = 1;

	// smooth scroll (AetherSDR waterfallScrollProgressRows / ...SampleOffsetUnit)
	QElapsedTimer clock, scrollClock;
	float scrollDistance = 0.0f;
	float msPerRow = 100.0f;
	qint64 rowTimes[16];
	int rowTimeCount = 0, rowTimeIdx = 0;
	float scrollProgress() const;

	int texRow(int ring) const { return H - 1 - ring; }	// the newest row goes up (AetherSDR)

	// QRhi
	QRhi *r = nullptr;
	QRhiTexture *tex = nullptr, *frameTex = nullptr;
	QRhiSampler *sampler = nullptr, *frameSampler = nullptr;
	QRhiBuffer *ubo = nullptr, *vbo = nullptr;
	QRhiShaderResourceBindings *srb = nullptr;
	QRhiGraphicsPipeline *pipe = nullptr;
	void *pipeRp = nullptr;
	QVector<quint32> pipeRpFmt;
	int pipeSamples = 0;
};

#endif // WFRHI_H
