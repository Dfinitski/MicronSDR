/*
 * rgl.cpp - the drawing of the panorama recorded on the CPU and drawn with QRhi (see rgl.h).
 *
 * This file is part of MicronSDR (GPL-3).
 */
#include "rgl.h"

#include <rhi/qrhi.h>
#include <QFile>
#include <QDebug>
#include <cmath>
#include <cstring>

namespace rgl {

Context::Context()
{
	white.w = white.h = 1;
	white.data = QByteArray(4, char(0xFF));
	white.linMin = white.linMag = false;
	for(int i = 0; i < 16; i++)
		corr[i] = (i % 5 == 0) ? 1.0 : 0.0;
}

Context::~Context()
{
	releaseRhi();
}

// ---------------------------------------------------------------------------------------------
// textures

void Context::genTextures(int n, GLuint *ids)
{
	for(int i = 0; i < n; i++)
	{
		ids[i] = nextTex++;
		texs.insert(ids[i], Tex());
	}
}

void Context::releaseTex(Tex &t)
{
	delete t.srb; t.srb = nullptr;
	delete t.rs; t.rs = nullptr;
	delete t.rt; t.rt = nullptr;
	t.full = true;
	t.samplerDirty = true;
}

void Context::deleteTextures(int n, const GLuint *ids)
{
	for(int i = 0; i < n; i++)
	{
		auto it = texs.find(ids[i]);
		if(it == texs.end())
			continue;
		releaseTex(*it);
		texs.erase(it);
		if(boundTex == ids[i])
			boundTex = 0;
	}
}

void Context::texParameter(GLenum pname, GLint value)
{
	auto it = texs.find(boundTex);
	if(it == texs.end())
		return;
	Tex &t = *it;
	const bool lin = !(value == GL_NEAREST || value == GL_NEAREST_MIPMAP_NEAREST || value == GL_NEAREST_MIPMAP_LINEAR);
	const bool rep = (value == GL_REPEAT);
	switch(pname)
	{
	case GL_TEXTURE_MIN_FILTER: if(t.linMin != lin) { t.linMin = lin; t.samplerDirty = true; } break;
	case GL_TEXTURE_MAG_FILTER: if(t.linMag != lin) { t.linMag = lin; t.samplerDirty = true; } break;
	case GL_TEXTURE_WRAP_S: if(t.repS != rep) { t.repS = rep; t.samplerDirty = true; } break;
	case GL_TEXTURE_WRAP_T: if(t.repT != rep) { t.repT = rep; t.samplerDirty = true; } break;
	default: break;
	}
}

void Context::texImage2D(int w, int h, const void *rgba)
{
	auto it = texs.find(boundTex);
	if(it == texs.end() || w <= 0 || h <= 0)
		return;
	Tex &t = *it;
	const int bytes = w*h*4;
	if(rgba)
		t.data = QByteArray((const char *)rgba, bytes);
	else
		t.data = QByteArray(bytes, char(0));
	t.w = w;
	t.h = h;
	t.full = true;
}

void Context::texSubImage2D(int x, int y, int w, int h, const void *rgba)
{
	auto it = texs.find(boundTex);
	if(it == texs.end() || !rgba)
		return;
	Tex &t = *it;
	if(x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > t.w || y + h > t.h)
		return;
	char *dst = t.data.data();				// detaches from a pending full upload copy if shared
	const char *src = (const char *)rgba;
	for(int r = 0; r < h; r++)
		std::memcpy(dst + ((size_t)(y + r)*t.w + x)*4, src + (size_t)r*w*4, (size_t)w*4);
	if(!t.full)
	{
		if(t.dirtyY1 <= t.dirtyY0)
		{
			t.dirtyY0 = y;
			t.dirtyY1 = y + h;
		}
		else
		{
			t.dirtyY0 = qMin(t.dirtyY0, y);
			t.dirtyY1 = qMax(t.dirtyY1, y + h);
		}
	}
}

// glDrawArrays of strips and thin lines (the 3D panorama: ~100 rows of up to 2048 points every
// frame): the vertices go out as they are, with a strip / line topology, transformed with one
// matrix - no per-primitive triangles on the CPU
bool Context::drawArraysNative(GLenum mode, int first, int count)
{
	if(!vaPtr || count <= 0 || first < 0)
		return true;
	quint32 topo;
	if(mode == GL_TRIANGLE_STRIP)
		topo = 1;
	else if((mode == GL_LINE_STRIP || mode == GL_LINES) && (!stipple || stipPattern == 0xFFFF))
		topo = (mode == GL_LINES) ? 2 : 3;
	else
		return false;
	if((topo == 1 && count < 3) || (topo != 1 && count < 2))
		return true;							// nothing to draw

	// clip = corr * (x, y, z, 1): the coordinates are the panorama's (normalised) ones
	const double *m = corr;
	beginPrim();
	const quint32 key = primKey | (topo << 11);

	const int vElem = (vaType == GL_DOUBLE) ? 8 : 4;
	const int vStride = vaStride ? vaStride : vaSize*vElem;
	const int cElem = (caType == GL_UNSIGNED_BYTE) ? 1 : (caType == GL_DOUBLE ? 8 : 4);
	const int cStride = caStride ? caStride : caSize*cElem;
	const bool useCa = caPtr != nullptr;
	quint8 cur[4];
	for(int k = 0; k < 4; k++)
		cur[k] = (quint8)std::lround(qBound(0.0, curColor[k], 1.0)*255.0);

	const int idx = (int)verts.size();
	verts.resize(verts.size() + count);
	Vtx *o = verts.data() + idx;
	for(int i = first; i < first + count; i++, o++)
	{
		const char *p = (const char *)vaPtr + (size_t)i*vStride;
		double x = 0, y = 0, z = 0;
		if(vaType == GL_DOUBLE)
		{
			const double *d = (const double *)p;
			x = d[0]; y = d[1]; if(vaSize > 2) z = d[2];
		}
		else
		{
			const float *f = (const float *)p;
			x = f[0]; y = f[1]; if(vaSize > 2) z = f[2];
		}
		for(int r = 0; r < 4; r++)
			o->pos[r] = (float)(m[r]*x + m[4 + r]*y + m[8 + r]*z + m[12 + r]);
		if(useCa)
		{
			const char *q = (const char *)caPtr + (size_t)i*cStride;
			if(caType == GL_UNSIGNED_BYTE)
			{
				for(int k = 0; k < 4; k++)
					o->col[k] = (k < caSize) ? ((const quint8 *)q)[k] : 255;
			}
			else
			{
				for(int k = 0; k < 4; k++)
				{
					const double v = (k < caSize) ? (caType == GL_DOUBLE ? ((const double *)q)[k] : ((const float *)q)[k]) : 1.0;
					o->col[k] = (quint8)std::lround(qBound(0.0, v, 1.0)*255.0);
				}
			}
		}
		else
			std::memcpy(o->col, cur, 4);
		if(topo == 1)
		{
			o->uv[0] = 0.0f;
			o->uv[1] = 0.0f;
		}
		else
		{
			o->uv[0] = (float)lineHalfWidth();		// lines: the half width and the blend flag
			o->uv[1] = lineFlags(false, topo == 2);
		}
	}
	if(topo == 2)
		count &= ~1;
	cmds.push_back(Cmd{ key, topo == 1 ? primTex : 0, idx, count });	// strips are never joined to other draws
	return true;
}

// lines (and round points) for the antialiased line shader (shaders/rgl_line.*): the end points
// as they are, the shader makes a quad of the line width + 1 px around every segment and
// computes the coverage of each pixel (as GL_LINE_SMOOTH); horizontal and vertical lines lie on
// the pixel grid, so 1 px lines stay sharp
void Context::emitLinesGpu(GLenum mode, const std::vector<CVtx> &v)
{
	const int n = (int)v.size();
	const float hw = (mode == GL_POINTS) ? (float)(pointSizePx()*0.5) : (float)lineHalfWidth();
	const float bl = lineFlags(mode == GL_POINTS, mode == GL_POINTS || mode == GL_LINES);
	auto put = [&](const CVtx &a) {
		Vtx o;
		for(int r = 0; r < 4; r++)
			o.pos[r] = (float)(corr[r]*a.clip[0] + corr[4 + r]*a.clip[1] + corr[8 + r]*a.clip[2] + corr[12 + r]*a.clip[3]);
		for(int i = 0; i < 4; i++)
			o.col[i] = (quint8)std::lround(qBound(0.0, a.col[i], 1.0)*255.0);
		o.uv[0] = hw;
		o.uv[1] = bl;
		verts.push_back(o);
	};
	const int idx = (int)verts.size();
	quint32 topo = 3;
	if(mode == GL_POINTS)
	{
		topo = 2;								// a segment of length 0: a round dot
		for(int i = 0; i < n; i++)
		{
			put(v[i]);
			put(v[i]);
		}
	}
	else if(mode == GL_LINES)
	{
		topo = 2;
		for(int i = 0; i + 1 < n; i += 2)
		{
			put(v[i]);
			put(v[i + 1]);
		}
	}
	else
	{
		if(n < 2)
			return;
		for(int i = 0; i < n; i++)
			put(v[i]);
		if(mode == GL_LINE_LOOP && n > 2)
			put(v[0]);
	}
	const int cnt = (int)verts.size() - idx;
	if(cnt >= 2)
		cmds.push_back(Cmd{ primKey | (topo << 11), 0, idx, cnt });
}

bool Context::textured() const
{
	return tex2d && boundTex != 0 && texs.contains(boundTex);
}

void Context::beginPrim()
{
	primKey = stateKey();
	primTex = textured() ? boundTex : 0;
}

quint32 Context::stateKey() const
{
	auto f = [](GLenum e) -> quint32 {
		switch(e)
		{
		case GL_ZERO: return 0;
		case GL_ONE: return 1;
		case GL_SRC_COLOR: return 2;
		case GL_ONE_MINUS_SRC_COLOR: return 3;
		case GL_SRC_ALPHA: return 4;
		case GL_ONE_MINUS_SRC_ALPHA: return 5;
		case GL_DST_ALPHA: return 6;
		case GL_ONE_MINUS_DST_ALPHA: return 7;
		case GL_DST_COLOR: return 8;
		case GL_ONE_MINUS_DST_COLOR: return 9;
		default: return 1;
		}
	};
	quint32 k = 0;
	if(blend)
		k |= 1u | (f(blendSrc) << 3) | (f(blendDst) << 7);
	if(depthTest)
	{
		k |= 2u;
		if(depthWrite)
			k |= 4u;
	}
	return k;
}

void Context::toNdc(const CVtx &v, double out[3]) const
{
	const double w = (std::fabs(v.clip[3]) > 1e-12) ? v.clip[3] : 1e-12;
	out[0] = v.clip[0]/w;
	out[1] = v.clip[1]/w;
	out[2] = v.clip[2]/w;
}

void Context::pushVtx(const double clip[4], const double col[4], const double uv[2])
{
	Vtx o;
	double c[4];
	for(int r = 0; r < 4; r++)
		c[r] = corr[r]*clip[0] + corr[4 + r]*clip[1] + corr[8 + r]*clip[2] + corr[12 + r]*clip[3];
	for(int i = 0; i < 4; i++)
	{
		o.pos[i] = (float)c[i];
		o.col[i] = (quint8)std::lround(qBound(0.0, col[i], 1.0)*255.0);
	}
	o.uv[0] = (float)uv[0];
	o.uv[1] = (float)uv[1];
	const int idx = (int)verts.size();
	verts.push_back(o);
	if(!cmds.empty() && cmds.back().key == primKey && cmds.back().tex == primTex && cmds.back().first + cmds.back().count == idx)
		cmds.back().count++;
	else
		cmds.push_back(Cmd{ primKey, primTex, idx, 1 });
}

void Context::emitTri(const CVtx &a, const CVtx &b, const CVtx &c)
{
	pushVtx(a.clip, a.col, a.uv);
	pushVtx(b.clip, b.col, b.uv);
	pushVtx(c.clip, c.col, c.uv);
}

// a quad in pixel space (x, y in pixels, y up; z NDC) as two triangles
static void pxToClip(double px, double py, double z, int W, int H, double out[4])
{
	out[0] = px/W*2.0 - 1.0;
	out[1] = py/H*2.0 - 1.0;
	out[2] = z;
	out[3] = 1.0;
}

// a line of lineW pixels: a quad around the segment; axis-aligned lines are put on the pixel
// grid (as the non-antialiased GL line: one pixel row / column per pixel of width)
void Context::emitLine(const CVtx &a, const CVtx &b, double &stipPos)
{
	if(a.clip[3] <= 0 || b.clip[3] <= 0)
		return;
	double na[3], nb[3];
	toNdc(a, na);
	toNdc(b, nb);
	double ax = (na[0] + 1)*0.5*pxW, ay = (na[1] + 1)*0.5*pxH;
	double bx = (nb[0] + 1)*0.5*pxW, by = (nb[1] + 1)*0.5*pxH;
	const int wi = qMax(1, (int)std::lround(lineWidthPx()));
	const double hw = lineWidthPx()*0.5;
	auto snap = [wi](double v) { return (wi & 1) ? std::floor(v) + 0.5 : std::floor(v + 0.5); };
	if(std::fabs(ay - by) < 1e-3)
		ay = by = snap(ay);
	else if(std::fabs(ax - bx) < 1e-3)
		ax = bx = snap(ax);
	const double dx = bx - ax, dy = by - ay;
	const double len = std::sqrt(dx*dx + dy*dy);
	if(len < 1e-9)
		return;
	const double ux = dx/len, uy = dy/len;
	const double nx = -uy*hw, ny = ux*hw;

	auto piece = [&](double t0, double t1) {
		double p0x = ax + dx*t0, p0y = ay + dy*t0, z0 = na[2] + (nb[2] - na[2])*t0;
		double p1x = ax + dx*t1, p1y = ay + dy*t1, z1 = na[2] + (nb[2] - na[2])*t1;
		double c0[4], c1[4], uv0[2], uv1[2];
		for(int i = 0; i < 4; i++)
		{
			c0[i] = a.col[i] + (b.col[i] - a.col[i])*t0;
			c1[i] = a.col[i] + (b.col[i] - a.col[i])*t1;
		}
		for(int i = 0; i < 2; i++)
		{
			uv0[i] = a.uv[i] + (b.uv[i] - a.uv[i])*t0;
			uv1[i] = a.uv[i] + (b.uv[i] - a.uv[i])*t1;
		}
		double q0[4], q1[4], q2[4], q3[4];
		pxToClip(p0x + nx, p0y + ny, z0, pxW, pxH, q0);
		pxToClip(p1x + nx, p1y + ny, z1, pxW, pxH, q1);
		pxToClip(p1x - nx, p1y - ny, z1, pxW, pxH, q2);
		pxToClip(p0x - nx, p0y - ny, z0, pxW, pxH, q3);
		pushVtx(q0, c0, uv0); pushVtx(q1, c1, uv1); pushVtx(q2, c1, uv1);
		pushVtx(q0, c0, uv0); pushVtx(q2, c1, uv1); pushVtx(q3, c0, uv0);
	};

	if(!stipple || stipPattern == 0xFFFF)
	{
		piece(0.0, 1.0);
		stipPos += len;
		return;
	}
	// stipple: the 16-bit pattern along the line, one bit per stipFactor pixels
	const int n = (int)std::ceil(len);
	int runStart = -1;
	for(int s = 0; s <= n; s++)
	{
		bool on = false;
		if(s < n)
		{
			const int bit = ((int)((stipPos + s)/dpr/stipFactor)) & 15;
			on = (stipPattern >> bit) & 1;
		}
		if(on && runStart < 0)
			runStart = s;
		else if(!on && runStart >= 0)
		{
			piece(runStart/len, qMin((double)s, len)/len);
			runStart = -1;
		}
	}
	stipPos += len;
}

void Context::emitPoint(const CVtx &a)
{
	if(a.clip[3] <= 0)
		return;
	double na[3];
	toNdc(a, na);
	double x = (na[0] + 1)*0.5*pxW, y = (na[1] + 1)*0.5*pxH;
	const int si = qMax(1, (int)std::lround(pointSizePx()));
	if(si & 1)
	{
		x = std::floor(x) + 0.5;
		y = std::floor(y) + 0.5;
	}
	else
	{
		x = std::floor(x + 0.5);
		y = std::floor(y + 0.5);
	}
	const double h = si*0.5;
	double q0[4], q1[4], q2[4], q3[4];
	pxToClip(x - h, y - h, na[2], pxW, pxH, q0);
	pxToClip(x + h, y - h, na[2], pxW, pxH, q1);
	pxToClip(x + h, y + h, na[2], pxW, pxH, q2);
	pxToClip(x - h, y + h, na[2], pxW, pxH, q3);
	pushVtx(q0, a.col, a.uv); pushVtx(q1, a.col, a.uv); pushVtx(q2, a.col, a.uv);
	pushVtx(q0, a.col, a.uv); pushVtx(q2, a.col, a.uv); pushVtx(q3, a.col, a.uv);
}

// the triangle covers the centre region of the view (x, y) - for a triangle larger than the pick
// region, with no vertex or edge in it
// ---------------------------------------------------------------------------------------------
// a primitive to triangles (or to the line shader)

void Context::flushPrim(GLenum mode, const std::vector<CVtx> &v)
{
	const int n = (int)v.size();
	if(n == 0)
		return;
	beginPrim();
	if(mode == GL_POINTS || ((mode == GL_LINES || mode == GL_LINE_STRIP || mode == GL_LINE_LOOP)
	                         && (!stipple || stipPattern == 0xFFFF)))
	{
		emitLinesGpu(mode, v);
		return;
	}
	double stip = 0.0;
	switch(mode)
	{
	case GL_POINTS:
		for(int i = 0; i < n; i++)
			emitPoint(v[i]);
		break;
	case GL_LINES:
		for(int i = 0; i + 1 < n; i += 2)
		{
			stip = 0.0;						// the stipple starts again for every segment
			emitLine(v[i], v[i + 1], stip);
		}
		break;
	case GL_LINE_STRIP:
		for(int i = 0; i + 1 < n; i++)
			emitLine(v[i], v[i + 1], stip);
		break;
	case GL_LINE_LOOP:
		for(int i = 0; i + 1 < n; i++)
			emitLine(v[i], v[i + 1], stip);
		if(n > 2)
			emitLine(v[n - 1], v[0], stip);
		break;
	case GL_TRIANGLES:
		for(int i = 0; i + 2 < n; i += 3)
			emitTri(v[i], v[i + 1], v[i + 2]);
		break;
	case GL_TRIANGLE_STRIP:
		for(int i = 0; i + 2 < n; i++)
			emitTri(v[i], v[i + 1], v[i + 2]);
		break;
	case GL_TRIANGLE_FAN:
	case GL_POLYGON:
		for(int i = 1; i + 1 < n; i++)
			emitTri(v[0], v[i], v[i + 1]);
		break;
	case GL_QUADS:
		for(int i = 0; i + 3 < n; i += 4)
		{
			emitTri(v[i], v[i + 1], v[i + 2]);
			emitTri(v[i], v[i + 2], v[i + 3]);
		}
		break;
	case GL_QUAD_STRIP:
		for(int i = 0; i + 3 < n; i += 2)
		{
			emitTri(v[i], v[i + 1], v[i + 3]);
			emitTri(v[i], v[i + 3], v[i + 2]);
		}
		break;
	default:
		break;
	}
}

// ---------------------------------------------------------------------------------------------
// the frame on QRhi

static QShader loadShader(const char *name)
{
	QFile f(QStringLiteral(":/panshaders/") + QLatin1String(name));
	if(f.open(QIODevice::ReadOnly))
		return QShader::fromSerialized(f.readAll());
	qWarning("rgl: no shader %s", name);
	return QShader();
}

void Context::beginFrame(int pixelW, int pixelH)
{
	pxW = qMax(1, pixelW);
	pxH = qMax(1, pixelH);
	verts.clear();
	cmds.clear();
	customs.clear();
	frameValid = true;
}

void Context::setRhi(QRhi *nr)
{
	if(nr == r)
		return;
	releaseRhi();
	r = nr;
	if(r)
	{
		const QMatrix4x4 c = r->clipSpaceCorrMatrix();
		const float *d = c.constData();			// column-major
		for(int i = 0; i < 16; i++)
			corr[i] = d[i];
	}
}

void Context::custom(PrepareFn prepare, DrawFn draw)
{
	customs.push_back(Custom{ std::move(prepare), std::move(draw) });
	cmds.push_back(Cmd{ CUSTOM_KEY, 0, (int)customs.size() - 1, 0 });
}

void Context::releaseRhi()
{
	if(r)
		for(auto it = releaseHooks.begin(); it != releaseHooks.end(); ++it)
			it.value()();
	frameValid = false;
	for(auto it = texs.begin(); it != texs.end(); ++it)
		releaseTex(*it);
	releaseTex(white);
	qDeleteAll(pipes);
	pipes.clear();
	pipesRpDesc = nullptr;
	pipesRpFmt.clear();
	pipesSamples = 0;
	delete vbuf;
	vbuf = nullptr;
	vbufBytes = 0;
	delete lineSrb; lineSrb = nullptr;
	delete lineUbo; lineUbo = nullptr;
	delete lineCorners; lineCorners = nullptr;
	r = nullptr;
}

bool Context::ensureTexture(Tex &t, QRhiResourceUpdateBatch *u)
{
	if(!r || t.w <= 0 || t.h <= 0)
		return false;
	if(!t.rt || t.rt->pixelSize() != QSize(t.w, t.h))
	{
		delete t.srb; t.srb = nullptr;
		delete t.rt;
		t.rt = r->newTexture(QRhiTexture::RGBA8, QSize(t.w, t.h));
		if(!t.rt->create())
		{
			delete t.rt;
			t.rt = nullptr;
			return false;
		}
		t.full = true;
	}
	if(t.samplerDirty || !t.rs || !t.srb)
	{
		delete t.srb; t.srb = nullptr;
		delete t.rs;
		t.rs = r->newSampler(t.linMag ? QRhiSampler::Linear : QRhiSampler::Nearest,
		                     t.linMin ? QRhiSampler::Linear : QRhiSampler::Nearest,
		                     QRhiSampler::None,
		                     t.repS ? QRhiSampler::Repeat : QRhiSampler::ClampToEdge,
		                     t.repT ? QRhiSampler::Repeat : QRhiSampler::ClampToEdge);
		t.rs->create();
		t.srb = r->newShaderResourceBindings();
		t.srb->setBindings({ QRhiShaderResourceBinding::sampledTexture(0, QRhiShaderResourceBinding::FragmentStage, t.rt, t.rs) });
		t.srb->create();
		t.samplerDirty = false;
	}
	if(t.full)
	{
		QRhiTextureSubresourceUploadDescription d(t.data);
		d.setSourceSize(QSize(t.w, t.h));
		u->uploadTexture(t.rt, QRhiTextureUploadDescription(QRhiTextureUploadEntry(0, 0, d)));
		t.full = false;
		t.dirtyY0 = t.dirtyY1 = 0;
	}
	else if(t.dirtyY1 > t.dirtyY0)
	{
		const int y0 = t.dirtyY0, rows = t.dirtyY1 - t.dirtyY0;
		QRhiTextureSubresourceUploadDescription d(t.data.mid(y0*t.w*4, rows*t.w*4));
		d.setDestinationTopLeft(QPoint(0, y0));
		d.setSourceSize(QSize(t.w, rows));
		u->uploadTexture(t.rt, QRhiTextureUploadDescription(QRhiTextureUploadEntry(0, 0, d)));
		t.dirtyY0 = t.dirtyY1 = 0;
	}
	return true;
}

QRhiGraphicsPipeline *Context::pipeline(quint32 key, QRhiRenderTarget *rt, int sampleCount)
{
	QRhiRenderPassDescriptor *rp = rt->renderPassDescriptor();
	if(rp != pipesRpDesc || sampleCount != pipesSamples || rp->serializedFormat() != pipesRpFmt)
	{
		qDeleteAll(pipes);
		pipes.clear();
		pipesRpDesc = rp;
		pipesRpFmt = rp->serializedFormat();
		pipesSamples = sampleCount;
	}
	auto it = pipes.find(key);
	if(it != pipes.end())
		return *it;

	const quint32 topo = (key >> 11) & 3u;
	const bool line = (topo == 2 || topo == 3);
	static QShader vs, fs, lvs, lfs;
	if(!vs.isValid())
	{
		vs = loadShader("rgl.vert.qsb");
		fs = loadShader("rgl.frag.qsb");
		lvs = loadShader("rgl_line.vert.qsb");
		lfs = loadShader("rgl_line.frag.qsb");
	}
	if(line ? (!lvs.isValid() || !lfs.isValid() || !lineSrb) : (!vs.isValid() || !fs.isValid() || !white.srb))
		return nullptr;

	auto bf = [](quint32 i) -> QRhiGraphicsPipeline::BlendFactor {
		switch(i)
		{
		case 0: return QRhiGraphicsPipeline::Zero;
		case 1: return QRhiGraphicsPipeline::One;
		case 2: return QRhiGraphicsPipeline::SrcColor;
		case 3: return QRhiGraphicsPipeline::OneMinusSrcColor;
		case 4: return QRhiGraphicsPipeline::SrcAlpha;
		case 5: return QRhiGraphicsPipeline::OneMinusSrcAlpha;
		case 6: return QRhiGraphicsPipeline::DstAlpha;
		case 7: return QRhiGraphicsPipeline::OneMinusDstAlpha;
		case 8: return QRhiGraphicsPipeline::DstColor;
		case 9: return QRhiGraphicsPipeline::OneMinusDstColor;
		default: return QRhiGraphicsPipeline::One;
		}
	};
	QRhiGraphicsPipeline *p = r->newGraphicsPipeline();
	QRhiGraphicsPipeline::TargetBlend tb;
	tb.enable = (key & 1u) != 0;
	tb.srcColor = bf((key >> 3) & 15u);
	tb.dstColor = bf((key >> 7) & 15u);
	tb.srcAlpha = QRhiGraphicsPipeline::Zero;		// the alpha of the picture stays 1 (it is laid
	tb.dstAlpha = QRhiGraphicsPipeline::One;		// over the window as an opaque widget)
	tb.colorWrite = QRhiGraphicsPipeline::R | QRhiGraphicsPipeline::G | QRhiGraphicsPipeline::B;
	p->setTargetBlends({ tb });
	p->setDepthTest((key & 2u) != 0);
	p->setDepthWrite((key & 2u) != 0 && (key & 4u) != 0);	// GL: no depth writes without the test
	p->setDepthOp(QRhiGraphicsPipeline::Less);
	p->setTopology(topo == 1 ? QRhiGraphicsPipeline::TriangleStrip : QRhiGraphicsPipeline::Triangles);
	p->setSampleCount(sampleCount);
	QRhiVertexInputLayout il;
	if(line)
	{
		// binding 0: the corner of the quad (6 per segment); 1 / 2: the two end points of the
		// segment, per instance (GL_LINES: 2 vertices per instance, a strip: 1)
		p->setShaderStages({ { QRhiShaderStage::Vertex, lvs }, { QRhiShaderStage::Fragment, lfs } });
		const quint32 st = (quint32)sizeof(Vtx)*(topo == 2 ? 2 : 1);
		il.setBindings({ { 2*sizeof(float) },
		                 { st, QRhiVertexInputBinding::PerInstance },
		                 { st, QRhiVertexInputBinding::PerInstance } });
		il.setAttributes({ { 0, 0, QRhiVertexInputAttribute::Float2, 0 },
		                   { 1, 1, QRhiVertexInputAttribute::Float4, 0 },
		                   { 1, 2, QRhiVertexInputAttribute::UNormByte4, 4*sizeof(float) },
		                   { 1, 3, QRhiVertexInputAttribute::Float2, 4*sizeof(float) + 4 },
		                   { 2, 4, QRhiVertexInputAttribute::Float4, 0 },
		                   { 2, 5, QRhiVertexInputAttribute::UNormByte4, 4*sizeof(float) } });
		p->setShaderResourceBindings(lineSrb);
	}
	else
	{
		p->setShaderStages({ { QRhiShaderStage::Vertex, vs }, { QRhiShaderStage::Fragment, fs } });
		il.setBindings({ { (quint32)sizeof(Vtx) } });
		il.setAttributes({ { 0, 0, QRhiVertexInputAttribute::Float4, 0 },
		                   { 0, 1, QRhiVertexInputAttribute::UNormByte4, 4*sizeof(float) },
		                   { 0, 2, QRhiVertexInputAttribute::Float2, 4*sizeof(float) + 4 } });
		p->setShaderResourceBindings(white.srb);
	}
	p->setVertexInputLayout(il);
	p->setRenderPassDescriptor(rp);
	if(!p->create())
	{
		delete p;
		return nullptr;
	}
	pipes.insert(key, p);
	return p;
}

void Context::submit(QRhiCommandBuffer *cb, QRhiRenderTarget *rt, QRhiResourceUpdateBatch *u, int sampleCount)
{
	ensureTexture(white, u);
	for(auto it = texs.begin(); it != texs.end(); ++it)
		ensureTexture(*it, u);

	const int bytes = (int)(verts.size()*sizeof(Vtx));
	if(bytes > 0)
	{
		if(!vbuf || vbufBytes < bytes)
		{
			delete vbuf;
			vbufBytes = qMax(bytes + bytes/2, 64*1024);
			vbuf = r->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::VertexBuffer, vbufBytes);
			if(!vbuf->create())
			{
				delete vbuf;
				vbuf = nullptr;
				vbufBytes = 0;
			}
		}
		if(vbuf)
			u->updateDynamicBuffer(vbuf, 0, bytes, verts.data());
	}

	// the line shader: the quad corners (once) and the render target size (every frame)
	if(!lineCorners)
	{
		static const float corners[12] = { 0, -1,  1, -1,  1, 1,  0, -1,  1, 1,  0, 1 };
		lineCorners = r->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::VertexBuffer, sizeof(corners));
		lineCorners->create();
		u->uploadStaticBuffer(lineCorners, corners);
	}
	if(!lineUbo)
	{
		lineUbo = r->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, 16);
		lineUbo->create();
	}
	if(!lineSrb)
	{
		lineSrb = r->newShaderResourceBindings();
		lineSrb->setBindings({ QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::VertexStage, lineUbo) });
		lineSrb->create();
	}
	{
		const QSize sz = rt->pixelSize();
		const float vpData[4] = { (float)sz.width(), (float)sz.height(), 0.0f, 0.0f };
		u->updateDynamicBuffer(lineUbo, 0, sizeof(vpData), vpData);
	}

	for(const Custom &c : customs)
		if(c.prepare)
			c.prepare(r, u, rt, sampleCount);

	const QColor clr = QColor::fromRgbF(qBound(0.0, clearCol[0], 1.0), qBound(0.0, clearCol[1], 1.0),
	                                    qBound(0.0, clearCol[2], 1.0), 1.0);
	cb->beginPass(rt, clr, { 1.0f, 0 }, u);
	if(!cmds.empty())
	{
		const QSize sz = rt->pixelSize();
		const QRhiViewport viewport(0, 0, sz.width(), sz.height());
		const QRhiCommandBuffer::VertexInput vin(vbuf, 0);
		QRhiGraphicsPipeline *curPipe = nullptr;
		QRhiShaderResourceBindings *curSrb = nullptr;
		for(const Cmd &c : cmds)
		{
			if(c.key == CUSTOM_KEY)
			{
				const Custom &cu = customs[c.first];
				if(cu.draw)
					cu.draw(cb, viewport);
				curPipe = nullptr;				// it set its own pipeline and resources
				curSrb = nullptr;
				continue;
			}
			if(!vbuf || bytes <= 0)
				continue;
			QRhiGraphicsPipeline *p = pipeline(c.key, rt, sampleCount);
			if(!p)
				continue;
			const quint32 topo = (c.key >> 11) & 3u;
			if(topo == 2 || topo == 3)
			{
				if(p != curPipe)
				{
					cb->setGraphicsPipeline(p);
					cb->setViewport(viewport);
					curPipe = p;
					curSrb = nullptr;
				}
				if(curSrb != lineSrb)
				{
					cb->setShaderResources(lineSrb);
					curSrb = lineSrb;
				}
				const quint32 off = (quint32)(c.first*sizeof(Vtx));
				const QRhiCommandBuffer::VertexInput lin[3] = { { lineCorners, 0 }, { vbuf, off }, { vbuf, off + (quint32)sizeof(Vtx) } };
				cb->setVertexInput(0, 3, lin);
				const int segs = (topo == 2) ? c.count/2 : c.count - 1;
				if(segs > 0)
					cb->draw(6, (quint32)segs, 0, 0);
				continue;
			}
			if(p != curPipe || curSrb == lineSrb)
			{
				if(p != curPipe)
				{
					cb->setGraphicsPipeline(p);
					cb->setViewport(viewport);
				}
				cb->setVertexInput(0, 1, &vin);
				curPipe = p;
				curSrb = nullptr;
			}
			QRhiShaderResourceBindings *srb = white.srb;
			if(c.tex)
			{
				auto it = texs.constFind(c.tex);
				if(it != texs.constEnd() && it->srb)
					srb = it->srb;
			}
			if(srb != curSrb)
			{
				cb->setShaderResources(srb);
				curSrb = srb;
			}
			cb->draw((quint32)c.count, 1, (quint32)c.first, 0);
		}
	}
	cb->endPass();
}

// ---------------------------------------------------------------------------------------------
// the explicit drawing API

Context::CVtx Context::exV(double x, double y, double z, const QColor &c, double u, double v)
{
	CVtx o;
	o.clip[0] = x; o.clip[1] = y; o.clip[2] = z; o.clip[3] = 1.0;
	o.col[0] = c.redF(); o.col[1] = c.greenF(); o.col[2] = c.blueF(); o.col[3] = c.alphaF();
	o.uv[0] = u; o.uv[1] = v;
	return o;
}

// one draw with the explicit state: the drawing state of the recorder is set for it and put back
void Context::exEmit(GLenum mode, const std::vector<CVtx> &v, const ExDraw &d)
{
	if(v.empty())
		return;
	const bool sBlend = blend, sDepthTest = depthTest, sDepthWrite = depthWrite, sTex2d = tex2d;
	const bool sStipple = stipple, sSmooth = lineSmooth;
	const GLenum sSrc = blendSrc, sDst = blendDst;
	const GLuint sTex = boundTex;
	const double sLineW = lineW, sPointS = pointS;
	const int sFactor = stipFactor;
	const unsigned short sPattern = stipPattern;
	blend = ds.blend; blendSrc = GL_SRC_ALPHA; blendDst = GL_ONE_MINUS_SRC_ALPHA;
	depthTest = ds.depthTest; depthWrite = ds.depthWrite;
	tex2d = d.textured; boundTex = d.tex;
	lineW = d.width > 0 ? d.width : 1.0; lineSmooth = d.smooth; pointS = d.pointSize;
	stipple = (d.stipple != 0xFFFF); stipPattern = d.stipple; stipFactor = 1;
	flushPrim(mode, v);
	blend = sBlend; depthTest = sDepthTest; depthWrite = sDepthWrite; tex2d = sTex2d;
	stipple = sStipple; lineSmooth = sSmooth; blendSrc = sSrc; blendDst = sDst; boundTex = sTex;
	lineW = sLineW; pointS = sPointS; stipFactor = sFactor; stipPattern = sPattern;
}

void Context::fillTri(QPointF a, QPointF b, QPointF c, double z, const QColor &col)
{
	exEmit(GL_TRIANGLES, { exV(a.x(), a.y(), z, col), exV(b.x(), b.y(), z, col), exV(c.x(), c.y(), z, col) }, ExDraw());
}

void Context::fillQuad(const QPointF p[4], double z, const QColor &col)
{
	std::vector<CVtx> v;
	for(int i = 0; i < 4; i++)
		v.push_back(exV(p[i].x(), p[i].y(), z, col));
	exEmit(GL_QUADS, v, ExDraw());
}

void Context::fillQuad(const QPointF p[4], double z, const QColor c[4])
{
	std::vector<CVtx> v;
	for(int i = 0; i < 4; i++)
		v.push_back(exV(p[i].x(), p[i].y(), z, c[i]));
	exEmit(GL_QUADS, v, ExDraw());
}

void Context::fillRect(double x0, double y0, double x1, double y1, double z, const QColor &col)
{
	const QPointF p[4] = { { x0, y0 }, { x1, y0 }, { x1, y1 }, { x0, y1 } };
	fillQuad(p, z, col);
}

void Context::fillRectV(double x0, double y0, const QColor &c0, double x1, double y1, const QColor &c1, double z)
{
	const QPointF p[4] = { { x0, y0 }, { x1, y0 }, { x1, y1 }, { x0, y1 } };
	const QColor c[4] = { c0, c0, c1, c1 };
	fillQuad(p, z, c);
}

void Context::line(QPointF a, QPointF b, double z, const QColor &col, double width, bool smooth, quint16 stip)
{
	ExDraw d;
	d.width = width; d.smooth = smooth; d.stipple = stip;
	exEmit(GL_LINES, { exV(a.x(), a.y(), z, col), exV(b.x(), b.y(), z, col) }, d);
}

void Context::polyline(const QPointF *p, int n, double z, const QColor &col, double width, bool smooth,
                       bool closed, quint16 stip)
{
	if(n < 2)
		return;
	std::vector<CVtx> v;
	v.reserve(n);
	for(int i = 0; i < n; i++)
		v.push_back(exV(p[i].x(), p[i].y(), z, col));
	ExDraw d;
	d.width = width; d.smooth = smooth; d.stipple = stip;
	exEmit(closed ? GL_LINE_LOOP : GL_LINE_STRIP, v, d);
}

void Context::point(QPointF p, double z, const QColor &col, double size)
{
	ExDraw d;
	d.pointSize = size;
	exEmit(GL_POINTS, { exV(p.x(), p.y(), z, col) }, d);
}

void Context::arrays(ArrayPrim prim, const float *xyz, int vStride, const quint8 *rgba, int cStride, int n,
                     const QColor &col, double width, bool smooth)
{
	if(!xyz || n <= 0)
		return;
	// strips and lines go to the GPU as they are (drawArraysNative)
	const int sVaSize = vaSize, sVaStride = vaStride, sCaSize = caSize, sCaStride = caStride;
	const GLenum sVaType = vaType, sCaType = caType;
	const void *sVa = vaPtr, *sCa = caPtr;
	const bool sBlend = blend, sDepthTest = depthTest, sDepthWrite = depthWrite, sTex2d = tex2d, sStipple = stipple, sSmooth = lineSmooth;
	const GLenum sSrc = blendSrc, sDst = blendDst;
	const double sLineW = lineW;
	double sCol[4];
	for(int i = 0; i < 4; i++)
		sCol[i] = curColor[i];
	vaSize = 3; vaType = GL_FLOAT; vaStride = vStride*(int)sizeof(float); vaPtr = xyz;
	caSize = 4; caType = GL_UNSIGNED_BYTE; caStride = cStride; caPtr = rgba;
	blend = ds.blend; blendSrc = GL_SRC_ALPHA; blendDst = GL_ONE_MINUS_SRC_ALPHA;
	depthTest = ds.depthTest; depthWrite = ds.depthWrite; tex2d = false; stipple = false;
	lineSmooth = smooth; lineW = width > 0 ? width : 1.0;
	curColor[0] = col.redF(); curColor[1] = col.greenF(); curColor[2] = col.blueF(); curColor[3] = col.alphaF();
	drawArraysNative(prim == TriStrip ? GL_TRIANGLE_STRIP : (prim == LineStrip ? GL_LINE_STRIP : GL_LINES), 0, n);
	vaSize = sVaSize; vaStride = sVaStride; caSize = sCaSize; caStride = sCaStride; vaType = sVaType; caType = sCaType;
	vaPtr = sVa; caPtr = sCa;
	blend = sBlend; depthTest = sDepthTest; depthWrite = sDepthWrite; tex2d = sTex2d; stipple = sStipple; lineSmooth = sSmooth;
	blendSrc = sSrc; blendDst = sDst; lineW = sLineW;
	for(int i = 0; i < 4; i++)
		curColor[i] = sCol[i];
}

GLuint Context::texNew()
{
	GLuint id = 0;
	genTextures(1, &id);
	return id;
}

void Context::texImage(GLuint id, int w, int h, const void *rgba)
{
	const GLuint s = boundTex;
	boundTex = id;
	texImage2D(w, h, rgba);
	boundTex = s;
}

void Context::texImage(GLuint id, const QImage &src)
{
	if(src.isNull())
		return;
	const QImage img = src.convertToFormat(QImage::Format_RGBA8888);
	QByteArray packed(img.width()*img.height()*4, Qt::Uninitialized);
	for(int y = 0; y < img.height(); y++)
		std::memcpy(packed.data() + (size_t)y*img.width()*4, img.constScanLine(y), (size_t)img.width()*4);
	texImage(id, img.width(), img.height(), packed.constData());
}

void Context::texRows(GLuint id, int x, int y, int w, int h, const void *rgba)
{
	const GLuint s = boundTex;
	boundTex = id;
	texSubImage2D(x, y, w, h, rgba);
	boundTex = s;
}

void Context::texSampling(GLuint id, bool linMin, bool linMag, bool repeat)
{
	const GLuint s = boundTex;
	boundTex = id;
	texParameter(GL_TEXTURE_MIN_FILTER, linMin ? GL_LINEAR : GL_NEAREST);
	texParameter(GL_TEXTURE_MAG_FILTER, linMag ? GL_LINEAR : GL_NEAREST);
	texParameter(GL_TEXTURE_WRAP_S, repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
	texParameter(GL_TEXTURE_WRAP_T, repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
	boundTex = s;
}

void Context::texSampling(GLuint id, bool linear, bool repeat)
{
	texSampling(id, linear, linear, repeat);
}

void Context::texDelete(GLuint id)
{
	if(id)
		deleteTextures(1, &id);
}

QSize Context::texSize(GLuint id) const
{
	auto it = texs.constFind(id);
	return it == texs.constEnd() ? QSize() : QSize(it->w, it->h);
}

void Context::texRect(GLuint tex, double x0, double y0, double x1, double y1, double z,
                      double u0, double v0, double u1, double v1, const QColor &tint)
{
	ExDraw d;
	d.textured = true; d.tex = tex;
	exEmit(GL_QUADS, { exV(x0, y0, z, tint, u0, v0), exV(x1, y0, z, tint, u1, v0),
	                   exV(x1, y1, z, tint, u1, v1), exV(x0, y1, z, tint, u0, v1) }, d);
}

void Context::texQuad(GLuint tex, const QPointF p[4], const QPointF uv[4], double z, const QColor &tint)
{
	std::vector<CVtx> v;
	for(int i = 0; i < 4; i++)
		v.push_back(exV(p[i].x(), p[i].y(), z, tint, uv[i].x(), uv[i].y()));
	ExDraw d;
	d.textured = true; d.tex = tex;
	exEmit(GL_QUADS, v, d);
}

} // namespace rgl

// ---------------------------------------------------------------------------------------------
// RglWidget

RglWidget::RglWidget(QWidget *parent)
	: QRhiWidget(parent)
{
#ifdef Q_OS_WIN
	// Direct3D 11 (MICRON_PAN_API=gl: OpenGL, for comparison or old drivers)
	if(qEnvironmentVariable("MICRON_PAN_API").compare(QLatin1String("gl"), Qt::CaseInsensitive) == 0)
		setApi(QRhiWidget::Api::OpenGL);
	else
		setApi(QRhiWidget::Api::Direct3D11);
#endif
	// no multisampling: the panorama looks as it did with OpenGL (its default format had none);
	// smooth lines get their antialiasing in shaders/rgl_line.frag
	setSampleCount(1);
}

RglWidget::~RglWidget()
{
	ctx.releaseRhi();
}

void RglWidget::initialize(QRhiCommandBuffer *)
{
	if(ctx.rhi() != rhi())
		fullFrame = true;
	ctx.setRhi(rhi());
	if(!glInitialized)
	{
		glInitialized = true;
		initializeGL();
	}
	const QSize s = renderTarget()->pixelSize();
	if(s != lastSize)
	{
		lastSize = s;
		fullFrame = true;
		resizeGL(width(), height());
	}
}

void RglWidget::render(QRhiCommandBuffer *cb)
{
	const QSize px = renderTarget()->pixelSize();
	if(fullFrame || !ctx.hasFrame())
	{
		fullFrame = false;
		ctx.setDevicePixelRatio((double)px.width()/qMax(1, width()));
		ctx.beginFrame(px.width(), px.height());
		paintGL();
	}
	ctx.submit(cb, renderTarget(), rhi()->nextResourceUpdateBatch(), sampleCount());
}

void RglWidget::releaseResources()
{
	ctx.releaseRhi();
}

