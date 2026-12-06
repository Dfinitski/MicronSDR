/*
 * PanRhi.cpp - the new panorama of MicronSDR (Qt 6, QRhi). See PanRhi.h.
 * The waterfall method is from AetherSDR (GPL-3): src/gui/SpectrumWidget.cpp,
 * src/gui/SpectrumPreviewLogic.h (waterfallScrollProgressRows, waterfallScrollSampleOffsetUnit),
 * resources/shaders/texturedquad_rowframes.frag, spectrum.vert / .frag, overlay.vert / .frag.
 *
 * This file is part of MicronSDR (GPL-3).
 */
#include "PanRhi.h"
#ifdef MICRON_HAVE_PANRHI

#include <QFile>
#include <QPainter>
#include <QTimer>
#include <QResizeEvent>
#include <QVarLengthArray>
#include <QFontMetricsF>
#include <cmath>
#include <cstring>
#include <algorithm>

PanRhi::PanRhi(QWidget *parent)
	: QRhiWidget(parent)
{
#ifdef Q_OS_WIN
	// Direct3D 11 (MICRON_PAN_API=gl: OpenGL, for comparison or old drivers)
	if(qEnvironmentVariable("MICRON_PAN_API").compare(QLatin1String("gl"), Qt::CaseInsensitive) == 0)
		setApi(QRhiWidget::Api::OpenGL);
	else
		setApi(QRhiWidget::Api::Direct3D11);
#endif
	setMinimumSize(200, 120);
	wfFrames.fill(0.0f, WF_H * 4);
	wfCenters.fill(0.0, WF_H);
	clock.start();
	scrollTimer = new QTimer(this);
	scrollTimer->setTimerType(Qt::PreciseTimer);
	scrollTimer->setInterval(16);
	connect(scrollTimer, &QTimer::timeout, this, [this]() {
		update();
		if(!scrollClock.isValid() || scrollProgress() >= scrollDistance)
			scrollTimer->stop();		// the glide is over: the picture stays until the next row
	});
}

PanRhi::~PanRhi()
{
	releaseResources();
}

void PanRhi::setSpectrumShare(double share)
{
	specShare = qBound(0.1, share, 0.9);
	geomDirty = overlayDirty = true;
	update();
}

void PanRhi::setSpectrum(const float *dbm, int n, double f0Hz, double f1Hz, float minDbm, float maxDbm)
{
	if(n < 2 || !dbm)
		return;
	spec.resize(n);
	memcpy(spec.data(), dbm, n * sizeof(float));
	if(f0Hz != viewF0 || f1Hz != viewF1 || minDbm != levelMin || maxDbm != levelMax)
		overlayDirty = true;
	viewF0 = f0Hz;
	viewF1 = f1Hz;
	levelMin = minDbm;
	levelMax = qMax(maxDbm, minDbm + 1.0f);
	geomDirty = true;
	update();
}

// AetherSDR waterfallScrollProgressRows: rows the picture has glided since the last row
float PanRhi::scrollProgress() const
{
	if(!scrollClock.isValid() || !(msPerRow > 0.0f))
		return scrollDistance;
	return qBound(0.0f, (float)scrollClock.elapsed() / msPerRow, scrollDistance);
}

void PanRhi::addWaterfallLine(const uchar *rgba, int width, int dataN, double rowF0, double rowF1)
{
	if(!rgba || width <= 0 || dataN <= 0 || rowF1 <= rowF0)
		return;
	// the row in the texture width (Panarama makes 4096 texels: the same, no resampling)
	QByteArray row(WF_W * 4, Qt::Uninitialized);
	if(width == WF_W)
		memcpy(row.data(), rgba, WF_W * 4);
	else
	{
		const quint32 *src = (const quint32 *)rgba;
		quint32 *dst = (quint32 *)row.data();
		for(int i = 0; i < WF_W; i++)
			dst[i] = src[(qint64)i * width / WF_W];
		dataN = (int)((qint64)dataN * WF_W / width);
	}
	wfDataFrac = qBound(0.01f, (float)dataN / WF_W, 1.0f);

	// the newest row goes one above the previous (AetherSDR m_wfWriteRow)
	wfWriteRow = (wfWriteRow - 1 + WF_H) % WF_H;
	const double center = (rowF0 + rowF1) / 2.0;
	const double bw = rowF1 - rowF0;
	if(wfValidRows == 0)
		wfRefCenter = center;
	// float precision of the frame texture: centres are kept near the reference
	if(fabs(center - wfRefCenter) > 2.0e6)
	{
		wfRefCenter = center;
		for(int i = 0; i < WF_H; i++)
			wfFrames[i*4] = (float)(wfCenters[i] - wfRefCenter);
		wfFramesFullUpload = true;
	}
	wfCenters[wfWriteRow] = center;
	wfFrames[wfWriteRow*4 + 0] = (float)(center - wfRefCenter);
	wfFrames[wfWriteRow*4 + 1] = (float)bw;
	wfFrames[wfWriteRow*4 + 2] = 0.0f;
	wfFrames[wfWriteRow*4 + 3] = 0.0f;
	pendingRows.append({row, wfWriteRow});
	if(pendingRows.size() > WF_H)
		pendingRows.remove(0, pendingRows.size() - WF_H);
	if(wfValidRows < WF_H)
		wfValidRows++;

	// the row interval, measured over the last 16 rows (rows can come in pairs or threes)
	const qint64 now = clock.elapsed();
	rowTimes[rowTimeIdx] = now;
	rowTimeIdx = (rowTimeIdx + 1) % 16;
	if(rowTimeCount < 16)
		rowTimeCount++;
	if(rowTimeCount >= 4)
	{
		const qint64 oldest = rowTimes[(rowTimeIdx - rowTimeCount + 32) % 16];
		const float est = (float)(now - oldest) / (rowTimeCount - 1);
		if(est > 2.0f)
			msPerRow = qBound(10.0f, est, 5000.0f);
	}

	// the glide: what is left of the previous one plus this row
	const float left = scrollClock.isValid() ? scrollDistance - scrollProgress() : 0.0f;
	scrollDistance = qMin(left + 1.0f, 4.0f);
	scrollClock.restart();
	if(!scrollTimer->isActive())
		scrollTimer->start();
	update();
}

void PanRhi::resizeEvent(QResizeEvent *e)
{
	QRhiWidget::resizeEvent(e);
	geomDirty = overlayDirty = true;
}

QShader PanRhi::loadShader(const QString &name)
{
	QFile f(QStringLiteral(":/panshaders/") + name);
	if(f.open(QIODevice::ReadOnly))
		return QShader::fromSerialized(f.readAll());
	qWarning("PanRhi: no shader %s", qPrintable(name));
	return QShader();
}

void PanRhi::initialize(QRhiCommandBuffer *)
{
	if(r != rhi())
	{
		releaseResources();
		r = rhi();
	}
	if(wfPipe)
		return;
	if(!r)
		return;

	// waterfall: ring texture, per-row frequency frames, uniforms, quad
	wfTex = r->newTexture(QRhiTexture::RGBA8, QSize(WF_W, WF_H));
	wfTex->create();
	wfFrameTex = r->newTexture(QRhiTexture::RGBA32F, QSize(1, WF_H));
	wfFrameTex->create();
	wfSampler = r->newSampler(QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::None,
	                          QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge);
	wfSampler->create();
	wfFrameSampler = r->newSampler(QRhiSampler::Nearest, QRhiSampler::Nearest, QRhiSampler::None,
	                               QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge);
	wfFrameSampler->create();
	wfUbo = r->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, 16 * sizeof(float));
	wfUbo->create();
	wfVbo = r->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::VertexBuffer, 16 * sizeof(float));
	wfVbo->create();
	wfSrb = r->newShaderResourceBindings();
	wfSrb->setBindings({
		QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::FragmentStage, wfUbo),
		QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, wfTex, wfSampler),
		QRhiShaderResourceBinding::sampledTexture(2, QRhiShaderResourceBinding::FragmentStage, wfFrameTex, wfFrameSampler)
	});
	wfSrb->create();

	QRhiVertexInputLayout quadLayout;
	quadLayout.setBindings({ QRhiVertexInputBinding(4 * sizeof(float)) });
	quadLayout.setAttributes({
		QRhiVertexInputAttribute(0, 0, QRhiVertexInputAttribute::Float2, 0),
		QRhiVertexInputAttribute(0, 1, QRhiVertexInputAttribute::Float2, 2 * sizeof(float))
	});

	wfPipe = r->newGraphicsPipeline();
	wfPipe->setShaderStages({
		{ QRhiShaderStage::Vertex, loadShader(QStringLiteral("pan_wf.vert.qsb")) },
		{ QRhiShaderStage::Fragment, loadShader(QStringLiteral("pan_wf.frag.qsb")) }
	});
	wfPipe->setVertexInputLayout(quadLayout);
	wfPipe->setTopology(QRhiGraphicsPipeline::TriangleStrip);
	wfPipe->setShaderResourceBindings(wfSrb);
	wfPipe->setRenderPassDescriptor(renderTarget()->renderPassDescriptor());
	wfPipe->setSampleCount(sampleCount());
	wfPipe->create();

	// spectrum: fill and antialiased line, premultiplied alpha
	QRhiGraphicsPipeline::TargetBlend premul;
	premul.enable = true;
	premul.srcColor = QRhiGraphicsPipeline::One;
	premul.dstColor = QRhiGraphicsPipeline::OneMinusSrcAlpha;
	premul.srcAlpha = QRhiGraphicsPipeline::One;
	premul.dstAlpha = QRhiGraphicsPipeline::OneMinusSrcAlpha;

	lineSrb = r->newShaderResourceBindings();
	lineSrb->create();
	QRhiVertexInputLayout lineLayout;
	lineLayout.setBindings({ QRhiVertexInputBinding(7 * sizeof(float)) });
	lineLayout.setAttributes({
		QRhiVertexInputAttribute(0, 0, QRhiVertexInputAttribute::Float2, 0),
		QRhiVertexInputAttribute(0, 1, QRhiVertexInputAttribute::Float4, 2 * sizeof(float)),
		QRhiVertexInputAttribute(0, 2, QRhiVertexInputAttribute::Float, 6 * sizeof(float))
	});
	linePipe = r->newGraphicsPipeline();
	linePipe->setShaderStages({
		{ QRhiShaderStage::Vertex, loadShader(QStringLiteral("pan_line.vert.qsb")) },
		{ QRhiShaderStage::Fragment, loadShader(QStringLiteral("pan_line.frag.qsb")) }
	});
	linePipe->setVertexInputLayout(lineLayout);
	linePipe->setTopology(QRhiGraphicsPipeline::Triangles);
	linePipe->setTargetBlends({ premul });
	linePipe->setShaderResourceBindings(lineSrb);
	linePipe->setRenderPassDescriptor(renderTarget()->renderPassDescriptor());
	linePipe->setSampleCount(sampleCount());
	linePipe->create();

	// overlay picture (made at its real size in render)
	ovTex = r->newTexture(QRhiTexture::RGBA8, QSize(16, 16));
	ovTex->create();
	ovSampler = r->newSampler(QRhiSampler::Nearest, QRhiSampler::Nearest, QRhiSampler::None,
	                          QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge);
	ovSampler->create();
	ovVbo = r->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::VertexBuffer, 16 * sizeof(float));
	ovVbo->create();
	ovSrb = r->newShaderResourceBindings();
	ovSrb->setBindings({
		QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, ovTex, ovSampler)
	});
	ovSrb->create();
	ovPipe = r->newGraphicsPipeline();
	ovPipe->setShaderStages({
		{ QRhiShaderStage::Vertex, loadShader(QStringLiteral("pan_tex.vert.qsb")) },
		{ QRhiShaderStage::Fragment, loadShader(QStringLiteral("pan_tex.frag.qsb")) }
	});
	ovPipe->setVertexInputLayout(quadLayout);
	ovPipe->setTopology(QRhiGraphicsPipeline::TriangleStrip);
	ovPipe->setTargetBlends({ premul });
	ovPipe->setShaderResourceBindings(ovSrb);
	ovPipe->setRenderPassDescriptor(renderTarget()->renderPassDescriptor());
	ovPipe->setSampleCount(sampleCount());
	ovPipe->create();

	wfTexClear = true;
	wfFramesFullUpload = true;
	overlayDirty = geomDirty = true;
	rtSize = QSize();
}

void PanRhi::releaseResources()
{
	delete wfPipe; wfPipe = nullptr;
	delete wfSrb; wfSrb = nullptr;
	delete wfVbo; wfVbo = nullptr;
	delete wfUbo; wfUbo = nullptr;
	delete wfSampler; wfSampler = nullptr;
	delete wfFrameSampler; wfFrameSampler = nullptr;
	delete wfTex; wfTex = nullptr;
	delete wfFrameTex; wfFrameTex = nullptr;
	delete linePipe; linePipe = nullptr;
	delete lineSrb; lineSrb = nullptr;
	delete lineVbo; lineVbo = nullptr;
	lineVboBytes = 0;
	delete ovPipe; ovPipe = nullptr;
	delete ovSrb; ovSrb = nullptr;
	delete ovVbo; ovVbo = nullptr;
	delete ovSampler; ovSampler = nullptr;
	delete ovTex; ovTex = nullptr;
	r = nullptr;
}

// the grid and the texts of the spectrum area, in logical pixels on a picture of the real size
void PanRhi::paintOverlay(const QSize &px, qreal dpr)
{
	overlay = QImage(px, QImage::Format_RGBA8888_Premultiplied);
	overlay.fill(Qt::transparent);
	overlay.setDevicePixelRatio(dpr);
	QPainter p(&overlay);
	p.setRenderHint(QPainter::Antialiasing, false);
	const double w = px.width() / dpr;
	const double h = px.height() / dpr;
	const double hs = h * specShare;
	QFont font(QStringLiteral("Segoe UI"), 8);
	p.setFont(font);
	const QFontMetricsF fm(font);

	// dB lines every 10 dB
	const QColor grid(255, 255, 255, 34);
	const QColor text(200, 210, 220, 200);
	const double range = levelMax - levelMin;
	if(range > 0)
	{
		const double step = range > 120 ? 20.0 : 10.0;
		for(double db = std::ceil(levelMin / step) * step; db <= levelMax; db += step)
		{
			const double y = hs * (1.0 - (db - levelMin) / range);
			p.setPen(grid);
			p.drawLine(QPointF(0, y), QPointF(w, y));
			p.setPen(text);
			p.drawText(QPointF(4, y - 2), QString::number((int)db));
		}
	}
	// frequency lines: 1 / 2 / 5 x 10^k, about every 90 pixels
	const double span = viewF1 - viewF0;
	if(span > 0 && w > 10)
	{
		const double want = span * 90.0 / w;
		double step = std::pow(10.0, std::floor(std::log10(want)));
		if(step * 5 <= want) step *= 5;
		else if(step * 2 <= want) step *= 2;
		const int decimals = step >= 1e6 ? 1 : step >= 1e5 ? 2 : step >= 1e4 ? 2 : step >= 1e3 ? 3 : step >= 100 ? 4 : 5;
		for(double f = std::ceil(viewF0 / step) * step; f <= viewF1; f += step)
		{
			const double x = (f - viewF0) / span * w;
			p.setPen(grid);
			p.drawLine(QPointF(x, 0), QPointF(x, hs));
			const QString s = QString::number(f / 1e6, 'f', decimals);
			p.setPen(text);
			p.drawText(QPointF(x - fm.horizontalAdvance(s) / 2, hs - 4), s);
		}
	}
	// the border between the spectrum and the waterfall
	p.setPen(QColor(255, 255, 255, 70));
	p.drawLine(QPointF(0, hs), QPointF(w, hs));
	p.end();
	ovF0 = viewF0; ovF1 = viewF1; ovMin = levelMin; ovMax = levelMax;
}

void PanRhi::ensureOverlayTexture(QRhiResourceUpdateBatch *u, const QSize &px)
{
	if(ovTex->pixelSize() != px)
	{
		ovTex->setPixelSize(px);
		ovTex->create();
		ovSrb->setBindings({
			QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, ovTex, ovSampler)
		});
		ovSrb->create();
	}
	u->uploadTexture(ovTex, overlay);
}

// spectrum fill (gradient) and line (a ribbon with an edge coordinate for antialiasing), NDC
void PanRhi::buildLineGeometry(const QSize &px)
{
	lineVerts.clear();
	const int n = spec.size();
	if(n < 2 || px.width() < 2 || px.height() < 2)
		return;
	const bool yUp = r->isYUpInNDC();
	const float ySpec = (float)(1.0 - 2.0 * specShare);		// the bottom of the spectrum area
	const float range = levelMax - levelMin;
	auto yOf = [&](float db) {
		float t = qBound(0.0f, (db - levelMin) / range, 1.0f);
		return ySpec + t * (1.0f - ySpec);
	};
	auto put = [&](float x, float y, const float *c, float edge) {
		lineVerts << x << (yUp ? y : -y) << c[0] << c[1] << c[2] << c[3] << edge;
	};
	lineVerts.reserve((n - 1) * 12 * 7);

	// fill: from the trace down to the bottom of the area
	const float fr = fillColor.redF(), fg = fillColor.greenF(), fb = fillColor.blueF();
	for(int i = 0; i < n - 1; i++)
	{
		const float x0 = -1.0f + 2.0f * i / (n - 1);
		const float x1 = -1.0f + 2.0f * (i + 1) / (n - 1);
		const float y0 = yOf(spec[i]), y1 = yOf(spec[i + 1]);
		const float a0 = 0.10f + 0.45f * (y0 - ySpec) / (1.0f - ySpec);
		const float a1 = 0.10f + 0.45f * (y1 - ySpec) / (1.0f - ySpec);
		const float cT0[4] = { fr*a0, fg*a0, fb*a0, a0 };
		const float cT1[4] = { fr*a1, fg*a1, fb*a1, a1 };
		const float cB[4]  = { fr*0.06f, fg*0.06f, fb*0.06f, 0.06f };
		put(x0, y0, cT0, 0); put(x1, y1, cT1, 0); put(x0, ySpec, cB, 0);
		put(x1, y1, cT1, 0); put(x1, ySpec, cB, 0); put(x0, ySpec, cB, 0);
	}

	// line: about 1.5 pixels wide, plus one pixel of antialiasing on each side
	const float hw = 0.75f * (float)devicePixelRatio() + 1.0f;
	const float sx = 2.0f / px.width(), sy = 2.0f / px.height();
	const float lc[4] = { lineColor.redF(), lineColor.greenF(), lineColor.blueF(), 1.0f };
	for(int i = 0; i < n - 1; i++)
	{
		const float x0 = -1.0f + 2.0f * i / (n - 1);
		const float x1 = -1.0f + 2.0f * (i + 1) / (n - 1);
		const float y0 = yOf(spec[i]), y1 = yOf(spec[i + 1]);
		// the normal in pixels
		float dx = (x1 - x0) / sx, dy = (y1 - y0) / sy;
		float len = std::sqrt(dx*dx + dy*dy);
		if(len < 1e-6f)
			continue;
		const float nx = -dy / len * hw * sx, ny = dx / len * hw * sy;
		put(x0 + nx, y0 + ny, lc, -1); put(x0 - nx, y0 - ny, lc, 1); put(x1 + nx, y1 + ny, lc, -1);
		put(x0 - nx, y0 - ny, lc, 1); put(x1 - nx, y1 - ny, lc, 1); put(x1 + nx, y1 + ny, lc, -1);
	}
}

void PanRhi::render(QRhiCommandBuffer *cb)
{
	if(!wfPipe)
		return;
	QRhiResourceUpdateBatch *u = r->nextResourceUpdateBatch();
	const QSize px = renderTarget()->pixelSize();
	const bool yUp = r->isYUpInNDC();
	if(px != rtSize)
	{
		rtSize = px;
		geomDirty = overlayDirty = true;
		// waterfall quad: below the spectrum; v = 0 at the top (the newest row). One texture row
		// per screen pixel (as AetherSDR: its ring is as high as the waterfall): v runs over the
		// rows that fit, not over the whole ring - squeezing 1024 rows into a few hundred pixels
		// made the rows flicker as they glided
		const float top = (float)(1.0 - 2.0 * specShare), bot = -1.0f;
		const float t = yUp ? top : -top, b = yUp ? bot : -bot;
		const int wfPx = qBound(1, (int)std::lround(px.height() * (1.0 - specShare)), WF_H);
		const float vMax = (float)wfPx / WF_H;
		const float wfq[16] = { -1, t, 0, 0,   1, t, 1, 0,   -1, b, 0, vMax,   1, b, 1, vMax };
		u->updateDynamicBuffer(wfVbo, 0, sizeof(wfq), wfq);
		const float T = yUp ? 1.0f : -1.0f, B = -T;
		const float ovq[16] = { -1, T, 0, 0,   1, T, 1, 0,   -1, B, 0, 1,   1, B, 1, 1 };
		u->updateDynamicBuffer(ovVbo, 0, sizeof(ovq), ovq);
	}

	// waterfall texture: cleared once, then the new rows
	if(wfTexClear)
	{
		QImage black(WF_W, WF_H, QImage::Format_RGBA8888);
		black.fill(Qt::black);
		u->uploadTexture(wfTex, black);
		wfTexClear = false;
	}
	if(!pendingRows.isEmpty())
	{
		QVarLengthArray<QRhiTextureUploadEntry, 8> entries;
		for(const PendingRow &pr : pendingRows)
		{
			QRhiTextureSubresourceUploadDescription d(pr.rgba);
			d.setSourceSize(QSize(WF_W, 1));
			d.setDestinationTopLeft(QPoint(0, pr.row));
			entries.append(QRhiTextureUploadEntry(0, 0, d));
			if(!wfFramesFullUpload)
			{
				QRhiTextureSubresourceUploadDescription fd(
					QByteArray((const char *)&wfFrames[pr.row * 4], 4 * sizeof(float)));
				fd.setSourceSize(QSize(1, 1));
				fd.setDestinationTopLeft(QPoint(0, pr.row));
				u->uploadTexture(wfFrameTex, QRhiTextureUploadDescription(QRhiTextureUploadEntry(0, 0, fd)));
			}
		}
		QRhiTextureUploadDescription desc;
		desc.setEntries(entries.cbegin(), entries.cend());
		u->uploadTexture(wfTex, desc);
		pendingRows.clear();
	}
	if(wfFramesFullUpload)
	{
		QRhiTextureSubresourceUploadDescription fd(
			QByteArray((const char *)wfFrames.constData(), wfFrames.size() * sizeof(float)));
		fd.setSourceSize(QSize(1, WF_H));
		u->uploadTexture(wfFrameTex, QRhiTextureUploadDescription(QRhiTextureUploadEntry(0, 0, fd)));
		wfFramesFullUpload = false;
	}

	// waterfall uniforms (AetherSDR waterfallScrollSampleOffsetUnit)
	const float progress = scrollProgress();
	const float scrollOff = scrollClock.isValid() ? (scrollDistance - progress) / WF_H : 0.0f;
	const double vCenter = (viewF0 + viewF1) / 2.0;
	const float ubo[16] = {
		(float)wfWriteRow / WF_H,
		(float)(vCenter - wfRefCenter),
		(float)(viewF1 - viewF0),
		wfDataFrac,
		scrollOff,
		1.0f / WF_H,
		(float)WF_H,
		(float)wfValidRows,
		(float)WF_W,
		0, 0, 0,
		0.0f, 0.0f, 0.0f, 1.0f			// floor colour: black
	};
	u->updateDynamicBuffer(wfUbo, 0, sizeof(ubo), ubo);

	// overlay
	if(overlayDirty || ovF0 != viewF0 || ovF1 != viewF1 || ovMin != levelMin || ovMax != levelMax)
	{
		paintOverlay(px, devicePixelRatio());
		ensureOverlayTexture(u, px);
		overlayDirty = false;
	}

	// spectrum geometry
	if(geomDirty)
	{
		buildLineGeometry(px);
		const int bytes = lineVerts.size() * sizeof(float);
		if(bytes > lineVboBytes)
		{
			delete lineVbo;
			lineVboBytes = qMax(bytes, 64 * 1024);
			lineVbo = r->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::VertexBuffer, lineVboBytes);
			lineVbo->create();
		}
		if(bytes > 0)
			u->updateDynamicBuffer(lineVbo, 0, bytes, lineVerts.constData());
		geomDirty = false;
	}

	cb->beginPass(renderTarget(), QColor(8, 10, 16), { 1.0f, 0 }, u);
	cb->setViewport(QRhiViewport(0, 0, px.width(), px.height()));

	cb->setGraphicsPipeline(wfPipe);
	cb->setShaderResources(wfSrb);
	const QRhiCommandBuffer::VertexInput wfIn(wfVbo, 0);
	cb->setVertexInput(0, 1, &wfIn);
	cb->draw(4);

	if(lineVbo && !lineVerts.isEmpty())
	{
		cb->setGraphicsPipeline(linePipe);
		cb->setShaderResources(lineSrb);
		const QRhiCommandBuffer::VertexInput lIn(lineVbo, 0);
		cb->setVertexInput(0, 1, &lIn);
		cb->draw(lineVerts.size() / 7);
	}

	cb->setGraphicsPipeline(ovPipe);
	cb->setShaderResources(ovSrb);
	const QRhiCommandBuffer::VertexInput oIn(ovVbo, 0);
	cb->setVertexInput(0, 1, &oIn);
	cb->draw(4);

	cb->endPass();
}

#endif // MICRON_HAVE_PANRHI
