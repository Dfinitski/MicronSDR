/*
 * This file is part of MicronSDR, a modified version of ExpertSDR
 *
 * MicronSDR is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3, or (at your option)
 * any later version.
 *
 * 3D panorama after deskHPSDR (src/waterfall.c, waterfall_3d_*), see Pan3D.h.
 */

#include "Pan3D.h"
#include <QMutexLocker>
#include <cmath>
#include <cstring>
#include <algorithm>

Pan3D::Pan3D()
    : stopReq(false), dirty(false), head(0), count(0), viewValid(false),
      outW(0), outH(0), outNew(false)
{
    rows.resize(DEPTH);
    memset(&view, 0, sizeof(view));
}

Pan3D::~Pan3D()
{
    {
        QMutexLocker lk(&mx);
        stopReq = true;
        cv.wakeAll();
    }
    wait();
}

void Pan3D::clear()
{
    QMutexLocker lk(&mx);
    head = 0;
    count = 0;
    dirty = true;
    cv.wakeAll();
}

void Pan3D::addRow(const float *db, int dataN, int stripN, double F0, double F1)
{
    if(!db || dataN <= 0 || F1 <= F0)
        return;
    {
        QMutexLocker lk(&mx);
        Row &r = rows[head];
        r.db.assign(db, db + dataN + qMax(0, stripN));
        r.dataN = dataN;
        r.stripN = qMax(0, stripN);
        r.F0 = F0;
        r.F1 = F1;
        head = (head + 1) % DEPTH;
        if(count < DEPTH)
            count++;
        dirty = true;
        cv.wakeAll();
    }
    if(!isRunning())
        start(QThread::LowPriority);
}

void Pan3D::setView(const View &v)
{
    if(v.w < 2 || v.h < 2)
        return;
    {
        QMutexLocker lk(&mx);
        bool same = viewValid && v.w == view.w && v.h == view.h && v.f0 == view.f0 && v.f1 == view.f1 &&
                    v.low == view.low && v.high == view.high && memcmp(v.lut, view.lut, sizeof(view.lut)) == 0;
        if(same)
            return;
        view = v;
        viewValid = true;
        dirty = true;
        cv.wakeAll();
    }
    if(!isRunning())
        start(QThread::LowPriority);
}

bool Pan3D::takeImage(std::vector<unsigned char> &img, int &w, int &h)
{
    QMutexLocker lk(&mx);
    if(!outNew)
        return false;
    outNew = false;
    img.swap(out);
    w = outW;
    h = outH;
    return true;
}

// One stored line on the screen columns: a column narrower than a texel takes the linear
// interpolation at its centre, a wider one the maximum of the texels it covers (no carrier is
// lost after zooming out). Outside the line: its noise strip, repeated (as the waterfall).
void Pan3D::resampleRow(const Row &r, float *out, int w, double f0, double f1)
{
    const float *db = r.db.data();
    const int dataN = r.dataN, stripN = r.stripN;
    auto fetch = [&](long j) -> float {
        if(j >= 0 && j < dataN)
            return db[j];
        if(stripN <= 0)
            return db[j < 0 ? 0 : dataN - 1];
        long k = j % stripN;
        if(k < 0)
            k += stripN;
        return db[dataN + k];
    };
    const double texHz = (r.F1 - r.F0) / dataN;
    const double colHz = (f1 - f0) / w;
    const double span = colHz / texHz;          // texels per column
    for(int x = 0; x < w; x++)
    {
        double ja = (f0 + x*colHz - r.F0) / texHz;
        if(span <= 1.0)
        {
            double jc = ja + 0.5*span - 0.5;
            double jf = floor(jc);
            long j0 = (long)jf;
            float t = (float)(jc - jf);
            out[x] = (1.0f - t)*fetch(j0) + t*fetch(j0 + 1);
        }
        else
        {
            long i0 = (long)floor(ja);
            long i1 = (long)ceil(ja + span) - 1;
            long step = qMax(1L, (i1 - i0) / 64);
            float m = fetch(i0);
            for(long i = i0 + step; i <= i1; i += step)
            {
                float v = fetch(i);
                if(v > m)
                    m = v;
            }
            out[x] = m;
        }
    }
}

void Pan3D::run()
{
    QElapsedTimer clk;
    clk.start();
    qint64 lastStart = -1000;
    std::vector<std::vector<float> > grid;
    std::vector<unsigned char> buf;
    View *v = new View;
    for(;;)
    {
        mx.lock();
        while(!stopReq && !(dirty && viewValid))
            cv.wait(&mx);
        if(stopReq)
        {
            mx.unlock();
            break;
        }
        // at most ~30 pictures per second (a zoom drag asks for one on every redraw)
        qint64 since = clk.elapsed() - lastStart;
        if(since < 30)
        {
            mx.unlock();
            msleep((unsigned long)(30 - since));
            continue;
        }
        dirty = false;
        *v = view;
        int n = count;
        grid.resize(n);
        for(int age = 0; age < n; age++)
        {
            int idx = ((head - 1 - age) % DEPTH + DEPTH) % DEPTH;
            grid[age].resize(v->w);
            resampleRow(rows[idx], grid[age].data(), v->w, v->f0, v->f1);
        }
        mx.unlock();
        lastStart = clk.elapsed();

        buf.resize((size_t)v->w * v->h * 4);
        renderTerrain(buf.data(), v->w, v->h, grid, v->low, v->high, v->lut);

        mx.lock();
        out.swap(buf);
        outW = v->w;
        outH = v->h;
        outNew = true;
        mx.unlock();
    }
    delete v;
}

// ---------------- the picture: deskHPSDR waterfall_3d_render_sync ----------------

static inline void put(unsigned char *rgba, int w, int h, int x, int y,
                       unsigned char r, unsigned char g, unsigned char b)
{
    if(x < 0 || x >= w || y < 0 || y >= h)
        return;
    unsigned char *p = rgba + ((size_t)y * w + x) * 4;
    p[0] = r;
    p[1] = g;
    p[2] = b;
    p[3] = 255;
}

void Pan3D::renderTerrain(unsigned char *rgba, int w, int h,
                          const std::vector<std::vector<float> > &rowsIn,
                          float low, float high, const unsigned char lut[LUT_N][3])
{
    for(size_t i = 0; i < (size_t)w * h; i++)
    {
        rgba[i*4 + 0] = 0;
        rgba[i*4 + 1] = 0;
        rgba[i*4 + 2] = 0;
        rgba[i*4 + 3] = 255;
    }
    const int n = (int)rowsIn.size();
    if(n < 2 || h < 24 || w < 2 || !(high > low))
        return;

    // smoothed along the time (depth) axis only: 1/4, 1/2, 1/4
    std::vector<std::vector<float> > sm(n, std::vector<float>(w));
    for(int age = 0; age < n; age++)
    {
        const float *newer = rowsIn[age > 0 ? age - 1 : age].data();
        const float *cur = rowsIn[age].data();
        const float *older = rowsIn[age + 1 < n ? age + 1 : age].data();
        float *o = sm[age].data();
        for(int x = 0; x < w; x++)
            o[x] = 0.25f*newer[x] + 0.50f*cur[x] + 0.25f*older[x];
    }

    // colours: the waterfall palette; weak signals get more colour separation (the lower 30 %
    // of the scale as x^0.75, the rest unchanged) - as deskHPSDR
    enum { CLUT = 2048 };
    static thread_local unsigned char col[CLUT][3];
    for(int i = 0; i < CLUT; i++)
    {
        float p = (float)i / (CLUT - 1);
        if(p > 0.0f && p < 0.30f)
        {
            float q = p * (1.0f / 0.30f);
            float root = sqrtf(q);
            p = 0.30f * root * sqrtf(root);
        }
        int k = (int)(p * (LUT_N - 1) + 0.5f);
        k = std::min(std::max(k, 0), LUT_N - 1);
        col[i][0] = lut[k][0];
        col[i][1] = lut[k][1];
        col[i][2] = lut[k][2];
    }
    auto colour = [&](float norm, unsigned char *r, unsigned char *g, unsigned char *b) {
        if(!(norm > 0.0f))
            norm = 0.0f;
        if(norm > 1.0f)
            norm = 1.0f;
        int i = (int)(norm * (CLUT - 1) + 0.5f);
        *r = col[i][0];
        *g = col[i][1];
        *b = col[i][2];
    };

    // Perspective: the newest spectrum with full width at the front, older ones recede upwards
    // and shrink towards the centre; depth steps interpolated between captured spectra
    const double depth_span = h * 0.62;
    const double amplitude_span = h * 0.82;
    const double perspective_shrink = 0.18;     // the oldest keeps 82 % of the width
    const double signal_range = (double)high - (double)low;
    const double inv_signal_range = 1.0 / signal_range;
    const float inv_colour_range = 1.0f / (high - low);
    const double centre = 0.5 * (double)(w - 1);
    // depth steps between two spectra: deskHPSDR draws 10; here as many as the pixel height
    // shows (each step at most one pixel deeper), 2..10 - the same picture, 2..4 times faster
    const double slicePx = depth_span / (double)(DEPTH - 1);
    const int interp = std::min(10, std::max(2, (int)ceil(slicePx)));

    for(int age = n - 2; age >= 0; age--)
    {
        const float *newer = sm[age].data();
        const float *older = sm[age + 1].data();
        double newer_real_depth = (double)age / (double)(DEPTH - 1);
        double older_real_depth = (double)(age + 1) / (double)(DEPTH - 1);
        // from the older sub-step to the newer one: back-to-front occlusion
        for(int sub = interp - 1; sub >= 0; sub--)
        {
            double t_near = (double)sub / (double)interp;
            double t_far = (double)(sub + 1) / (double)interp;
            double near_depth = newer_real_depth + (older_real_depth - newer_real_depth) * t_near;
            double far_depth = newer_real_depth + (older_real_depth - newer_real_depth) * t_far;
            double near_scale = 1.0 - perspective_shrink * near_depth;
            double far_scale = 1.0 - perspective_shrink * far_depth;
            double inv_near_scale = 1.0 / near_scale;
            double inv_far_scale = 1.0 / far_scale;
            double near_left = centre - centre * near_scale;
            double near_right = centre + centre * near_scale;
            double far_left = centre - centre * far_scale;
            double far_right = centre + centre * far_scale;
            int near_base = h - 2 - (int)lround(near_depth * depth_span);
            int far_base = h - 2 - (int)lround(far_depth * depth_span);
            double age_gain = 1.0 - 0.15 * near_depth;
            int x0 = std::max(0, (int)ceil(std::max(near_left, far_left)));
            int x1 = std::min(w - 1, (int)floor(std::min(near_right, far_right)));
            if(x1 < x0)
                continue;
            const float tn = (float)t_near, tf = (float)t_far;
            const float lowF = low, invR = (float)inv_signal_range, ampF = (float)amplitude_span;
            const int gain256 = (int)(age_gain * 256.0 + 0.5);
            const bool ridge = (sub == 0 && (age & 1) == 0);
            // source positions are linear in x: stepped, not recomputed
            double source_near = ((double)x0 - near_left) * inv_near_scale;
            double source_far = ((double)x0 - far_left) * inv_far_scale;
            for(int x = x0; x <= x1; x++, source_near += inv_near_scale, source_far += inv_far_scale)
            {
                // newer and older spectrum at the same two positions (linear interpolation)
                float sn0, so0, sn1, so1;
                {
                    double sx = source_near;
                    if(sx <= 0.0) { sn0 = newer[0]; so0 = older[0]; }
                    else if(sx >= (double)(w - 1)) { sn0 = newer[w - 1]; so0 = older[w - 1]; }
                    else
                    {
                        int i = (int)sx;
                        float f = (float)(sx - i);
                        sn0 = newer[i] + f*(newer[i + 1] - newer[i]);
                        so0 = older[i] + f*(older[i + 1] - older[i]);
                    }
                    sx = source_far;
                    if(sx <= 0.0) { sn1 = newer[0]; so1 = older[0]; }
                    else if(sx >= (double)(w - 1)) { sn1 = newer[w - 1]; so1 = older[w - 1]; }
                    else
                    {
                        int i = (int)sx;
                        float f = (float)(sx - i);
                        sn1 = newer[i] + f*(newer[i + 1] - newer[i]);
                        so1 = older[i] + f*(older[i + 1] - older[i]);
                    }
                }
                float s_near = sn0 + tn * (so0 - sn0);
                float s_far = sn1 + tf * (so1 - sn1);
                float nn = (s_near - lowF) * invR;
                float no = (s_far - lowF) * invR;
                nn = nn < 0.0f ? 0.0f : (nn > 1.0f ? 1.0f : nn);
                no = no < 0.0f ? 0.0f : (no > 1.0f ? 1.0f : no);
                int yn = near_base - (int)lrintf(nn * ampF);
                int yo = far_base - (int)lrintf(no * ampF);
                yn = std::min(std::max(yn, 0), h - 1);
                yo = std::min(std::max(yo, 0), h - 1);
                int y0 = std::min(yn, yo);
                int y1 = std::max(yn, yo);
                unsigned char cr, cg, cb;
                colour((std::max(s_near, s_far) - low) * inv_colour_range, &cr, &cg, &cb);
                const int rr = (cr * gain256) >> 8, gg = (cg * gain256) >> 8, bb = (cb * gain256) >> 8;
                // ribbon from y0 to y1, shade 1.0 at the top .. 0.82 at the bottom
                const int spanY = y1 - y0;
                const float dShade = spanY > 0 ? 0.18f / spanY : 0.0f;
                float shade = 1.0f;
                unsigned char *q = rgba + ((size_t)y0 * w + x) * 4;
                const size_t stride = (size_t)w * 4;
                for(int py = y0; py <= y1; py++, q += stride, shade -= dShade)
                {
                    q[0] = (unsigned char)(rr * shade);
                    q[1] = (unsigned char)(gg * shade);
                    q[2] = (unsigned char)(bb * shade);
                }
                // sparse ridges: only real (not interpolated) spectra, every second one
                if(ridge)
                {
                    unsigned char *r = rgba + ((size_t)yn * w + x) * 4;
                    r[0] = (unsigned char)rr;
                    r[1] = (unsigned char)gg;
                    r[2] = (unsigned char)bb;
                }
            }
        }
    }

    // the newest spectrum as a solid front face down to the waterfall, fading downwards
    {
        const float *front = sm[0].data();
        const int front_base = h - 1;
        for(int x = 0; x < w; x++)
        {
            float sample = front[x];
            double norm = std::min(1.0, std::max(0.0, ((double)sample - low) / signal_range));
            int ridge_y = front_base - (int)lround(norm * amplitude_span);
            ridge_y = std::min(std::max(ridge_y, 0), h - 1);
            unsigned char rr, gg, bb;
            colour((sample - low) * inv_colour_range, &rr, &gg, &bb);
            int spanY = std::max(1, front_base - ridge_y);
            for(int y = ridge_y; y <= front_base; y++)
            {
                double t = (double)(y - ridge_y) / (double)spanY;
                double shade = 1.0 - 0.60 * t;
                put(rgba, w, h, x, y,
                    (unsigned char)((double)rr * shade),
                    (unsigned char)((double)gg * shade),
                    (unsigned char)((double)bb * shade));
            }
            put(rgba, w, h, x, ridge_y, rr, gg, bb);
        }
    }
}
