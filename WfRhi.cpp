/*
 * WfRhi.cpp - the waterfall of the panorama drawn with QRhi, after AetherSDR (see WfRhi.h).
 *
 * This file is part of MicronSDR (GPL-3).
 */
#include "WfRhi.h"

#include <rhi/qrhi.h>
#include <QFile>
#include <cmath>
#include <cstring>

static QShader wfLoadShader(const char *name)
{
	QFile f(QStringLiteral(":/panshaders/") + QLatin1String(name));
	if(f.open(QIODevice::ReadOnly))
		return QShader::fromSerialized(f.readAll());
	qWarning("WfRhi: no shader %s", name);
	return QShader();
}

WfRhi::WfRhi(int ringRows)
	: H(qMax(16, ringRows))
{
	img = QByteArray(W*H*4, char(0));
	dirty.assign(H, 0);
	frames.assign((size_t)H*4, 0.0f);
	centers.assign(H, 0.0);
	clock.start();
}

WfRhi::~WfRhi()
{
	release();
}

void WfRhi::release()
{
	delete pipe; pipe = nullptr;
	delete srb; srb = nullptr;
	delete vbo; vbo = nullptr;
	delete ubo; ubo = nullptr;
	delete sampler; sampler = nullptr;
	delete frameSampler; frameSampler = nullptr;
	delete tex; tex = nullptr;
	delete frameTex; frameTex = nullptr;
	pipeRp = nullptr;
	pipeRpFmt.clear();
	pipeSamples = 0;
	r = nullptr;
	fullUpload = true;
	framesDirty = true;
}

void WfRhi::setRow(int ring, const uchar *rgba, int width, int dataN, double f0, double f1, bool isNew)
{
	if(ring < 0 || ring >= H || !rgba || width <= 0)
		return;
	const int row = texRow(ring);
	char *dst = img.data() + (size_t)row*W*4;
	if(width == W)
		std::memcpy(dst, rgba, (size_t)W*4);
	else
	{
		const quint32 *src = (const quint32 *)rgba;
		quint32 *d = (quint32 *)dst;
		for(int i = 0; i < W; i++)
			d[i] = src[(qint64)i*width/W];
		dataN = (int)((qint64)dataN*W/width);
	}
	if(!dirty[row])
	{
		dirty[row] = 1;
		dirtyCount++;
	}
	if(dataN > 0 && f1 > f0)
	{
		dataFrac = qBound(0.01f, (float)dataN/W, 1.0f);
		const double center = (f0 + f1)/2.0;
		if(!refValid)
		{
			refCenter = center;
			refValid = true;
		}
		// float precision of the frame texture: the centres are kept near the reference
		if(std::fabs(center - refCenter) > 2.0e6)
		{
			refCenter = center;
			for(int i = 0; i < H; i++)
				frames[(size_t)i*4] = (float)(centers[i] - refCenter);
		}
		centers[row] = center;
		frames[(size_t)row*4 + 0] = (float)(center - refCenter);
		frames[(size_t)row*4 + 1] = (float)(f1 - f0);
	}
	else
	{
		frames[(size_t)row*4 + 0] = 0.0f;
		frames[(size_t)row*4 + 1] = 0.0f;			// no range: the floor colour
	}
	framesDirty = true;

	if(!isNew)
		return;
	// the line interval, measured over the last 16 lines (they can come in pairs)
	const qint64 now = clock.elapsed();
	rowTimes[rowTimeIdx] = now;
	rowTimeIdx = (rowTimeIdx + 1) % 16;
	if(rowTimeCount < 16)
		rowTimeCount++;
	if(rowTimeCount >= 4)
	{
		const qint64 oldest = rowTimes[(rowTimeIdx - rowTimeCount + 32) % 16];
		const float est = (float)(now - oldest)/(rowTimeCount - 1);
		if(est > 2.0f)
			msPerRow = qBound(10.0f, est, 5000.0f);
	}
	// the glide: what is left of the previous one plus this line (at most 4 lines behind)
	const float left = scrollClock.isValid() ? scrollDistance - scrollProgress() : 0.0f;
	scrollDistance = qMin(left + 1.0f, 4.0f);
	scrollClock.restart();
}

void WfRhi::clearRow(int ring)
{
	if(ring < 0 || ring >= H)
		return;
	const int row = texRow(ring);
	std::memset(img.data() + (size_t)row*W*4, 0, (size_t)W*4);
	if(!dirty[row])
	{
		dirty[row] = 1;
		dirtyCount++;
	}
	frames[(size_t)row*4 + 0] = frames[(size_t)row*4 + 1] = 0.0f;
	framesDirty = true;
}

// AetherSDR waterfallScrollProgressRows: the lines the picture has glided since the last line
float WfRhi::scrollProgress() const
{
	if(!scrollClock.isValid() || !(msPerRow > 0.0f))
		return scrollDistance;
	return qBound(0.0f, (float)scrollClock.elapsed()/msPerRow, scrollDistance);
}

bool WfRhi::gliding() const
{
	return scrollClock.isValid() && scrollProgress() < scrollDistance;
}

void WfRhi::setFrame(double viewF0, double viewF1, int validRows, int newestRing,
                     float yTop, float yBot, float z, int areaPx)
{
	vF0 = viewF0;
	vF1 = viewF1;
	valid = qBound(0, validRows, H);
	newest = ((newestRing % H) + H) % H;
	qTop = yTop;
	qBot = yBot;
	qZ = z;
	qPx = qMax(1, areaPx);
}

void WfRhi::prepare(QRhi *nr, QRhiResourceUpdateBatch *u, QRhiRenderTarget *rt, int sampleCount)
{
	if(nr != r)
	{
		release();
		r = nr;
	}
	if(!r)
		return;
	if(!tex)
	{
		tex = r->newTexture(QRhiTexture::RGBA8, QSize(W, H));
		tex->create();
		frameTex = r->newTexture(QRhiTexture::RGBA32F, QSize(1, H));
		frameTex->create();
		sampler = r->newSampler(QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::None,
		                        QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge);
		sampler->create();
		frameSampler = r->newSampler(QRhiSampler::Nearest, QRhiSampler::Nearest, QRhiSampler::None,
		                             QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge);
		frameSampler->create();
		ubo = r->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, 16*sizeof(float));
		ubo->create();
		vbo = r->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::VertexBuffer, 4*6*sizeof(float));
		vbo->create();
		srb = r->newShaderResourceBindings();
		srb->setBindings({
			QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::FragmentStage, ubo),
			QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, tex, sampler),
			QRhiShaderResourceBinding::sampledTexture(2, QRhiShaderResourceBinding::FragmentStage, frameTex, frameSampler)
		});
		srb->create();
		fullUpload = true;
		framesDirty = true;
	}

	// the pipeline: the depth test and write of the old waterfall quads, no blending, alpha kept
	QRhiRenderPassDescriptor *rp = rt->renderPassDescriptor();
	if(!pipe || rp != pipeRp || rp->serializedFormat() != pipeRpFmt || sampleCount != pipeSamples)
	{
		delete pipe;
		pipe = r->newGraphicsPipeline();
		pipe->setShaderStages({
			{ QRhiShaderStage::Vertex, wfLoadShader("rgl_wf.vert.qsb") },
			{ QRhiShaderStage::Fragment, wfLoadShader("pan_wf.frag.qsb") }
		});
		QRhiVertexInputLayout il;
		il.setBindings({ { 6*sizeof(float) } });
		il.setAttributes({ { 0, 0, QRhiVertexInputAttribute::Float4, 0 },
		                   { 0, 1, QRhiVertexInputAttribute::Float2, 4*sizeof(float) } });
		pipe->setVertexInputLayout(il);
		pipe->setTopology(QRhiGraphicsPipeline::TriangleStrip);
		QRhiGraphicsPipeline::TargetBlend tb;
		tb.colorWrite = QRhiGraphicsPipeline::R | QRhiGraphicsPipeline::G | QRhiGraphicsPipeline::B;
		pipe->setTargetBlends({ tb });
		pipe->setDepthTest(true);
		pipe->setDepthWrite(true);
		pipe->setDepthOp(QRhiGraphicsPipeline::Less);
		pipe->setSampleCount(sampleCount);
		pipe->setShaderResourceBindings(srb);
		pipe->setRenderPassDescriptor(rp);
		if(!pipe->create())
		{
			delete pipe;
			pipe = nullptr;
		}
		pipeRp = rp;
		pipeRpFmt = rp->serializedFormat();
		pipeSamples = sampleCount;
	}

	// the lines: all of them after a new texture or many new ones (a recolouring), else the
	// changed rows
	if(fullUpload || dirtyCount > H/4)
	{
		QRhiTextureSubresourceUploadDescription d(img);
		d.setSourceSize(QSize(W, H));
		u->uploadTexture(tex, QRhiTextureUploadDescription(QRhiTextureUploadEntry(0, 0, d)));
		fullUpload = false;
	}
	else if(dirtyCount > 0)
	{
		QVarLengthArray<QRhiTextureUploadEntry, 16> entries;
		for(int row = 0; row < H; row++)
		{
			if(!dirty[row])
				continue;
			QRhiTextureSubresourceUploadDescription d(img.mid(row*W*4, W*4));
			d.setSourceSize(QSize(W, 1));
			d.setDestinationTopLeft(QPoint(0, row));
			entries.append(QRhiTextureUploadEntry(0, 0, d));
		}
		QRhiTextureUploadDescription desc;
		desc.setEntries(entries.cbegin(), entries.cend());
		u->uploadTexture(tex, desc);
	}
	if(dirtyCount > 0)
	{
		std::fill(dirty.begin(), dirty.end(), 0);
		dirtyCount = 0;
	}
	if(framesDirty)
	{
		QRhiTextureSubresourceUploadDescription fd(QByteArray((const char *)frames.data(), (int)(frames.size()*sizeof(float))));
		fd.setSourceSize(QSize(1, H));
		u->uploadTexture(frameTex, QRhiTextureUploadDescription(QRhiTextureUploadEntry(0, 0, fd)));
		framesDirty = false;
	}

	// the quad: x -1 .. 1, the area from qTop to qBot; v = 0 at the top (the newest line), one
	// texture row per screen pixel (AetherSDR: its ring is as high as the waterfall)
	const QMatrix4x4 corr = r->clipSpaceCorrMatrix();
	const float vMax = (float)qPx/H;
	const float xs[4] = { -1, 1, -1, 1 }, ys[4] = { qTop, qTop, qBot, qBot };
	const float us[4] = { 0, 1, 0, 1 }, vs[4] = { 0, 0, vMax, vMax };
	float q[24];
	for(int i = 0; i < 4; i++)
	{
		const QVector4D p = corr.map(QVector4D(xs[i], ys[i], qZ, 1.0f));
		q[i*6 + 0] = p.x(); q[i*6 + 1] = p.y(); q[i*6 + 2] = p.z(); q[i*6 + 3] = p.w();
		q[i*6 + 4] = us[i]; q[i*6 + 5] = vs[i];
	}
	u->updateDynamicBuffer(vbo, 0, sizeof(q), q);

	// the uniforms (pan_wf.frag; AetherSDR waterfallScrollSampleOffsetUnit)
	const float scrollOff = scrollClock.isValid() ? (scrollDistance - scrollProgress())/H : 0.0f;
	const double vCenter = (vF0 + vF1)/2.0;
	const float uni[16] = {
		(float)texRow(newest)/H,
		(float)(vCenter - refCenter),
		(float)(vF1 - vF0),
		dataFrac,
		scrollOff,
		1.0f/H,
		(float)H,
		(float)valid,
		(float)W,
		0, 0, 0,
		0.0f, 0.0f, 0.0f, 1.0f				// the floor colour: black (no line yet)
	};
	u->updateDynamicBuffer(ubo, 0, sizeof(uni), uni);
}

void WfRhi::draw(QRhiCommandBuffer *cb, const QRhiViewport &vp)
{
	if(!pipe || !srb || !vbo)
		return;
	cb->setGraphicsPipeline(pipe);
	cb->setViewport(vp);
	cb->setShaderResources(srb);
	const QRhiCommandBuffer::VertexInput in(vbo, 0);
	cb->setVertexInput(0, 1, &in);
	cb->draw(4);
}

